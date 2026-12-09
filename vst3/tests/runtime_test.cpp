/* SPDX-License-Identifier: GPL-3.0-only */
#include "../src/Plugin.cpp"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/vst/utility/memoryibstream.h"
#include <cassert>
#include <future>
#include <iostream>
using namespace voice;
struct Spy:U::Implements<U::Directly<IComponentHandler>> {
    int changes=0;
    tresult PLUGIN_API beginEdit(ParamID)override{return kResultOk;}
    tresult PLUGIN_API performEdit(ParamID,ParamValue)override{++changes;return kResultOk;}
    tresult PLUGIN_API endEdit(ParamID)override{return kResultOk;}
    tresult PLUGIN_API restartComponent(int32)override{return kResultOk;}
};
struct Run {
    Plugin* p;float l[256]{},r[256]{},inL[256]{},inR[256]{};float* out[2]{l,r};float* in[2]{inL,inR};
    AudioBusBuffers bus{},input{};EventList events;ProcessData data{};
    explicit Run(uint32_t seed=123,int mode=kRealtime,int sampleSize=kSample32):p(new Plugin(seed)){
        assert(p->initialize(nullptr)==kResultOk);ProcessSetup setup{mode,sampleSize,256,48000};assert(p->setupProcessing(setup)==kResultOk);
        bus.numChannels=2;bus.channelBuffers32=out;input.numChannels=2;input.channelBuffers32=in;
        data.numSamples=256;data.numOutputs=1;data.outputs=&bus;data.symbolicSampleSize=kSample32;data.inputEvents=&events;
    }
    void start(){assert(p->setActive(true)==kResultOk);assert(p->setProcessing(true)==kResultOk);}
    void note(int ch=0){Event e{};e.type=Event::kNoteOnEvent;e.noteOn.channel=ch;e.noteOn.pitch=60;e.noteOn.velocity=.8;e.noteOn.noteId=1;events.addEvent(e);}
    void render(){assert(p->process(data)==kResultOk);events.clear();}
    void automate(int control,double value){ParameterChanges q;int32 ix=0,point=0;auto id=controlID(control);q.addParameterData(id,ix)->addPoint(0,value,point);data.inputParameterChanges=&q;render();data.inputParameterChanges=nullptr;}
    ~Run(){p->setProcessing(false);p->setActive(false);p->terminate();p->release();}
};
static void votraxPlayback(double rate, int frames) {
    std::array<std::vector<float>,JV_VTRX_COUNT> recordings;
    for(int mode=0;mode<JV_VTRX_COUNT;++mode){
        Run run;
        ProcessSetup setup{kRealtime,kSample32,256,rate};
        assert(run.p->setupProcessing(setup)==kResultOk);
        run.data.numSamples=frames;
        run.start();
        run.automate(Vtrx,jv_vtrx_normalized(mode));
        assert(run.p->control(Vtrx)==jv_vtrx_normalized(mode));
        run.note();
        for(int n=0;n<80;++n){
            run.render();
            recordings[mode].insert(recordings[mode].end(),run.l,run.l+frames);
        }
        double energy=0;
        for(float x:recordings[mode]){assert(std::isfinite(x));energy+=x*x;}
        if (!jv_voice_available(mode)) { assert(energy==0); continue; }
        assert(energy>.001);
        for(int other=0;other<mode;++other)assert(recordings[mode]!=recordings[other]);
    }
}

static void splitNote(Run& r,int ch,int pitch,bool on,int id){
 Event e{};e.type=on?Event::kNoteOnEvent:Event::kNoteOffEvent;
 if(on){e.noteOn.channel=ch;e.noteOn.pitch=pitch;e.noteOn.velocity=.8;e.noteOn.noteId=id;}
 else{e.noteOff.channel=ch;e.noteOff.pitch=pitch;e.noteOff.noteId=id;}
 r.events.addEvent(e);
}
static void voiceTransportStop() {
    Run run;
    assert(run.p->setDocument("#EN a"));
    run.start();
    ProcessContext ctx{};
    ctx.sampleRate = 48000;
    ctx.state = ProcessContext::kPlaying;
    run.data.processContext = &ctx;
    auto renderPeak = [&]() {
        run.render();
        if (ctx.state & ProcessContext::kPlaying) ctx.projectTimeSamples += run.data.numSamples;
        float peak = 0;
        for (auto channel : run.out)
            for (int i = 0; i < run.data.numSamples; ++i)
                peak = std::max(peak, std::abs(channel[i]));
        return peak;
    };
    splitNote(run, 0, 60, true, 1);
    splitNote(run, 4, 67, true, 2);
    for (int i = 0; i < 64; ++i) renderPeak();
    assert(renderPeak() > .001f);
    ParamID sustain;
    assert(run.p->getMidiControllerAssignment(0, 4, kCtrlSustainOnOff, sustain) == kResultOk);
    ParameterChanges pedal;
    int32 queue = 0, point = 0;
    pedal.addParameterData(sustain, queue)->addPoint(0, 1, point);
    run.data.inputParameterChanges = &pedal;
    renderPeak();
    run.data.inputParameterChanges = nullptr;
    splitNote(run, 4, 67, false, 2);
    renderPeak(); // Channel 4 is sustained, channel 0 still has a physical key down.
    ctx.state = 0;
    assert(renderPeak() > .001f); // Natural release tail.
    for (int i = 0; i < 375; ++i) renderPeak();
    assert(renderPeak() == 0);

    splitNote(run, 4, 67, true, 3);
    for (int i = 0; i < 40; ++i) renderPeak();
    assert(renderPeak() > .001f);
    splitNote(run, 4, 67, false, 3);
    for (int i = 0; i < 375; ++i) renderPeak();
    ctx.state = ProcessContext::kPlaying;
    ctx.projectTimeSamples = 0;
    assert(renderPeak() == 0);
}

static void speakPhrase() {
    for(double mode:{speakValue,robotValue}) for(double rate:{44100.,48000.,96000.}) {
        Run r(123), chord(123);
        const int frames=rate==44100. ? 64 : rate==48000. ? 127 : 256;
        for(auto* run:{&r,&chord}) {
            ProcessSetup setup{kRealtime,kSample32,frames,rate};
            assert(run->p->setupProcessing(setup)==kResultOk);
            assert(run->p->setParamNormalized(controlID(Newspeak),mode)==kResultOk);
            assert(run->p->setLanguage(4));
            assert(run->p->setDocument(u8"Да |200 да!\nНет"));
            run->data.numSamples=frames;
            run->start();
        }
        splitNote(chord,0,67,true,2);
        splitNote(chord,0,60,true,1);
        splitNote(r,0,60,true,1);
        r.render();chord.render();
        splitNote(chord,0,67,false,2);
        bool first=false,second=false;
        double tail=0;
        int total=int(rate*.8/frames);
        for(int b=1;b<total;++b) {
            r.render();chord.render();
            const auto word=r.p->currentWord();
            if(word) {
                unsigned at=(word>>10)&1023;
                first|=at==0;
                second|=at>0;
            }
            for(int i=0;i<frames;++i) {
                assert(r.l[i]==chord.l[i] && std::isfinite(r.l[i]));
                if(b>total-5)tail+=std::abs(r.l[i]);
            }
        }
        assert(first && second && tail<.001 && r.p->currentWord()==0);
        r.note();r.render();
        assert(r.p->currentWord()!=0);
        splitNote(r,0,60,true,9);r.render(); // supersede the previous note at the same pitch
        splitNote(r,0,60,false,1);r.render();
        assert(r.p->currentWord()!=0);
        splitNote(r,0,60,false,9);r.render();
        assert(r.p->currentWord()==0);
        for(int b=0;b<total;++b) {
            r.render();
            assert(r.p->currentWord()==0);
        }
        for(int i=0;i<frames;++i)assert(std::abs(r.l[i])<.0001);
        splitNote(r,0,60,true,10);splitNote(r,0,60,false,10);r.render();
        assert(r.p->currentWord()==0);
        r.note();r.render();
        assert(r.p->currentWord() && ((r.p->currentWord()>>10)&1023)==0);
        r.automate(Newspeak,1);
        for(int b=0;b<20;++b)r.render();
        double silence=0;
        for(int i=0;i<frames;++i)silence+=std::abs(r.l[i]);
        assert(silence<.001);
        r.note();r.render();
        assert(r.p->syllablePosition()==1);
    }
}
// Time the first vowel on a single held note, including automation inside that vowel.
static int firstVowelBlocks(double mode, double initial, double middle, double final, const char* text) {
    Run r;
    assert(r.p->setDocument(text));
    r.start();
    r.automate(Newspeak,mode);
    r.automate(SpeechRate,normalizedControl(SpeechRate,initial));
    r.note();
    for(int b=0;b<2000;++b) {
        if(b==4)r.automate(SpeechRate,normalizedControl(SpeechRate,middle));
        else if(b==16)r.automate(SpeechRate,normalizedControl(SpeechRate,final));
        else r.render();
        auto word=r.p->currentWord();
        if(b==0)assert(word);
        if(word && wordLast(word)==std::strlen(text))return b;
    }
    assert(false);
    return 0;
}

static void liveSpeakRate() {
    for(double mode:{speakValue,robotValue}) {
        const char* words="/500a e";
        int fast=firstVowelBlocks(mode,100,100,100,words);
        int stretched=firstVowelBlocks(mode,100,600,600,words);
        int reversed=firstVowelBlocks(mode,100,600,10,words);
        assert(stretched>fast*3 && reversed<fast && reversed>16);
        const char* fixed="#SR200 /500a e";
        assert(firstVowelBlocks(mode,100,600,10,fixed)==firstVowelBlocks(mode,100,100,100,fixed));
    }
}

static void speakLineAdvance(){
    for(double mode:{speakValue,robotValue}) {
        Run r;
        assert(r.p->setDocument("a =  \ne =\nu"));
        r.automate(Newspeak,mode);
        r.start();
        r.note();r.render();
        splitNote(r,0,60,false,1);r.render();
        for(int i=0;i<100;++i)r.render();
        assert(r.p->currentLine()==0 && !r.p->currentWord());
        r.note();
        for(int target:{1,2}) {
            for(int i=0;i<200 && r.p->currentLine()!=target;++i)r.render();
            assert(r.p->currentLine()==target && r.p->currentWord());
        }
        for(int i=0;i<100;++i)r.render();
        assert(r.p->currentLine()==2 && !r.p->currentWord());
        assert(r.p->setDocument("a =\ne =\nu ="));
        r.note();
        for(int i=0;i<200 && r.p->currentLine()!=0;++i)r.render();
        assert(r.p->currentLine()==0 && r.p->currentWord());
        splitNote(r,0,60,false,1);r.render();
        for(int i=0;i<100;++i)r.render();
        assert(r.p->currentLine()==0 && !r.p->currentWord());

        for(const char* first:{"=1","=01","\\=1","\\=01"}) {
            assert(r.p->setDocument(std::string("a =03\n\\=04\ne =2\nu ")+first));
            r.note();
            for(int target:{2,3,0}) {
                for(int i=0;i<200 && r.p->currentLine()!=target;++i)r.render();
                assert(r.p->currentLine()==target && r.p->currentWord());
            }
            splitNote(r,0,60,false,1);r.render();
        }
        r.p->pick(1);r.render(); // start on a line containing just a jump
        r.note();r.render();
        assert(r.p->currentLine()==3 && r.p->currentWord());

        splitNote(r,0,60,false,1);r.render();
        r.p->pick(11);r.render();
        r.note();r.render();
        assert(r.p->currentLine()==0 && r.p->currentWord());
    }
}

static void speakFollowsMidiCh2(){
    Run phrase(123), reference(123);
    for(auto* r:{&phrase,&reference}) {
        assert(r->p->setParamNormalized(controlID(Newspeak),speakValue)==kResultOk);
        assert(r->p->setParamNormalized(controlID(ExtInput),.5)==kResultOk);
        assert(r->p->setDocument("#DE a e"));
        r->start();
        splitNote(*r,1,48,true,8);
        r->note();
        r->render();
    }
    double pitchChanged=0;
    bool secondWord=false;
    for(int b=0;b<100;++b){
        if(b==8) {
            splitNote(phrase,1,48,false,8);
            splitNote(phrase,1,55,true,9);
            splitNote(phrase,1,60,true,10);
        }
        if(b==18){
            splitNote(phrase,1,55,false,9);
            splitNote(phrase,1,60,false,10);
        }
        if(b==27)splitNote(phrase,1,59,true,11);
        if(b==32)splitNote(phrase,1,67,true,12);
        phrase.render();reference.render();
        auto word=reference.p->currentWord();
        assert(phrase.p->currentWord()==word);
        secondWord|=word && ((word>>10)&1023)>4;
        for(int i=0;i<256;++i){
            if(b>=9 && b<18)pitchChanged+=std::abs(phrase.l[i]-reference.l[i]);
            if(b>=20 && b<27)assert(phrase.l[i]==0);
        }
    }
    assert(pitchChanged>1 && secondWord && !phrase.p->currentWord());
    phrase.note();phrase.render();
    assert(phrase.p->currentWord());
    splitNote(phrase,0,60,false,1);phrase.render(); // CH1 release while CH2 still holds the chord
    assert(!phrase.p->currentWord());
}
static void splitMidiChord(){
 Run a(123),b(123),c(123);
 for(auto r:{&a,&b,&c}){
  assert(r->p->setDocument("#EN aaaa\n#EN eeee"));
  assert(r->p->setParamNormalized(controlID(ExtInput),.5)==kResultOk);
  r->start();
  splitNote(*r,1,60,true,60);splitNote(*r,1,64,true,64);
  r->render();
  for(float v:r->l)assert(v==0);
  splitNote(*r,0,48,true,1);r->render();
 }
 double energy=0;
 for(int block=0;block<50;++block){a.render();b.render();c.render();for(float v:a.l)energy+=fabs(v);}
 assert(energy>1);
 splitNote(a,1,60,false,60);splitNote(a,1,67,true,67);
 splitNote(c,1,64,false,64);
 unsigned syllable=a.p->syllablePosition();double pitchChange=0,chordChange=0;
 for(int block=0;block<35;++block){a.render();b.render();c.render();
  for(int i=0;i<256;++i){pitchChange+=fabs(a.l[i]-b.l[i]);chordChange+=fabs(c.l[i]-b.l[i]);}}
 assert(pitchChange>1 && chordChange>1 && a.p->syllablePosition()==syllable);
 for(auto r:{&a,&b,&c}){splitNote(*r,0,48,false,1);r->render();}
 for(int i=0;i<150;++i){a.render();b.render();c.render();}
 assert(a.p->currentLine()==0);
 for(auto r:{&a,&b,&c}){splitNote(*r,0,1,true,11);r->render();assert(r->p->currentLine()==1);}
 for(auto r:{&a,&b,&c}){splitNote(*r,0,48,true,12);r->render();}
 double diff=0;for(int block=0;block<40;++block){a.render();b.render();for(int i=0;i<256;++i)diff+=fabs(a.l[i]-b.l[i]);}
 assert(diff>1);
 // A rhythm note can start silently and acquire a CH2 pitch later.
 {Run late(678);assert(late.p->setDocument("#EN aaaa"));
  assert(late.p->setParamNormalized(controlID(ExtInput),.5)==kResultOk);late.start();
  splitNote(late,0,48,true,91);
  for(int block=0;block<20;++block){late.render();for(float v:late.l)assert(v==0);}
  unsigned before=late.p->syllablePosition();
  splitNote(late,1,55,true,92);double sound=0;
  for(int block=0;block<40;++block){late.render();for(float v:late.l)sound+=fabs(v);}
  assert(sound>1 && late.p->syllablePosition()==before);
  splitNote(late,1,55,false,92);
  for(int block=0;block<8;++block)late.render();
  for(float v:late.l)assert(v==0);
  splitNote(late,0,48,false,91);late.render();}
 // CH2 chords may use more than the default eight-voice limit.
 Run eight(321),ten(321);
 for(auto r:{&eight,&ten}){
  assert(r->p->setDocument("#EN aaaa"));assert(r->p->setParamNormalized(controlID(ExtInput),.5)==kResultOk);r->start();
  for(int n=40;n<48;++n)splitNote(*r,1,n,true,n);
 }
 splitNote(ten,1,48,true,48);splitNote(ten,1,49,true,49);
 eight.render();ten.render();splitNote(eight,0,60,true,1);splitNote(ten,0,60,true,1);
 double extra=0;
 for(int block=0;block<50;++block){eight.render();ten.render();if(block>10)for(int i=0;i<256;++i)extra+=fabs(eight.l[i]-ten.l[i]);}
 assert(extra>1);
 // Mono, Unison and Chords stay active in the split mode.
 Run plain(555),colored(555);
 assert(colored.p->setParamNormalized(controlID(Mono),1)==kResultOk);
 assert(colored.p->setParamNormalized(controlID(Unison),1)==kResultOk);
 assert(colored.p->setParamNormalized(controlID(Chords),1)==kResultOk);
 for(auto r:{&plain,&colored}){
  assert(r->p->setDocument("#EN aaaa"));assert(r->p->setParamNormalized(controlID(ExtInput),.5)==kResultOk);r->start();
  for(int n:{48,52,55})splitNote(*r,1,n,true,n);
  r->render();splitNote(*r,0,60,true,1);
 }
 double layeredDiff=0;
 for(int block=0;block<40;++block){plain.render();colored.render();for(int i=0;i<256;++i)layeredDiff+=fabs(plain.l[i]-colored.l[i]);}
 assert(layeredDiff>1);
 // Sustain on CH2 keeps released pitch keys available for the next syllable.
 Run pedal(777),heldKey(777);
 for(auto r:{&pedal,&heldKey}){
  assert(r->p->setDocument("#EN aaaa"));assert(r->p->setParamNormalized(controlID(ExtInput),.5)==kResultOk);r->start();
  splitNote(*r,1,48,true,1);r->render();
 }
 ParameterChanges sustain;int32 queueIndex=0,pointIndex=0;
 sustain.addParameterData(4201,queueIndex)->addPoint(0,1,pointIndex);
 pedal.data.inputParameterChanges=&sustain;splitNote(pedal,1,48,false,1);pedal.render();
 pedal.data.inputParameterChanges=nullptr;heldKey.render();
 splitNote(pedal,0,60,true,2);splitNote(heldKey,0,60,true,2);
 for(int block=0;block<40;++block){pedal.render();heldKey.render();for(int i=0;i<256;++i)assert(pedal.l[i]==heldKey.l[i]);}
}

static void splitHostNoteOffAndStop(){
 // Hosts may provide a note ID only on one edge, or change it on release.
 for(int onId:{-1,41})for(int offId:{-1,41,99}){
  Run r(987);assert(r.p->setDocument("#EN aaaa"));
  assert(r.p->setParamNormalized(controlID(ExtInput),.5)==kResultOk);r.start();
  splitNote(r,1,48,true,onId);splitNote(r,0,60,true,onId);
  for(int b=0;b<20;++b)r.render();
  splitNote(r,0,60,false,offId);
  for(int b=0;b<120;++b)r.render();
  for(float v:r.l)assert(v==0);
 }
 // Exact note IDs still select the right overlapping same-pitch note.
 {Run both(984);assert(both.p->setDocument("#EN aaaa eeee"));
  assert(both.p->setParamNormalized(controlID(ExtInput),.5)==kResultOk);both.start();
  splitNote(both,1,48,true,1);splitNote(both,0,60,true,10);both.render();
  splitNote(both,0,60,true,20);both.render();splitNote(both,0,60,false,20);
  double energy=0;for(int b=0;b<50;++b){both.render();for(float v:both.l)energy+=fabs(v);}
  assert(energy>1);
  splitNote(both,0,60,false,10);for(int b=0;b<120;++b)both.render();for(float v:both.l)assert(v==0);}
 // A zero-velocity note-on must release a previously sounding pitch key.
 {Run r(986);assert(r.p->setDocument("#EN aaaa"));
  assert(r.p->setParamNormalized(controlID(ExtInput),.5)==kResultOk);r.start();
  splitNote(r,1,48,true,-1);splitNote(r,0,60,true,-1);for(int b=0;b<20;++b)r.render();
  Event zero{};zero.type=Event::kNoteOnEvent;zero.noteOn.channel=1;zero.noteOn.pitch=48;zero.noteOn.velocity=0;zero.noteOn.noteId=11;
  r.events.addEvent(zero);for(int b=0;b<20;++b)r.render();for(float v:r.l)assert(v==0);
  splitNote(r,1,50,true,-1);for(int b=0;b<10;++b)r.render();
  zero.noteOn.channel=0;zero.noteOn.pitch=60;zero.noteOn.noteId=12;
  r.events.addEvent(zero);for(int b=0;b<120;++b)r.render();for(float v:r.l)assert(v==0);}
 // Stopping a playing transport releases held notes even without NoteOff.
 {Run r(985);assert(r.p->setDocument("#EN aaaa"));
  assert(r.p->setParamNormalized(controlID(ExtInput),.5)==kResultOk);r.start();
  ProcessContext context{};context.sampleRate=48000;context.state=ProcessContext::kPlaying;r.data.processContext=&context;
  splitNote(r,1,48,true,-1);splitNote(r,0,60,true,-1);
  for(int b=0;b<20;++b){r.render();context.projectTimeSamples+=256;}
  context.state=0;
  for(int b=0;b<120;++b)r.render();for(float v:r.l)assert(v==0);
  // A fresh live performance remains possible while the transport is stopped.
  splitNote(r,1,50,true,-1);splitNote(r,0,60,true,-1);double energy=0;
  for(int b=0;b<20;++b){r.render();for(float v:r.l)energy+=fabs(v);}assert(energy>1);}
}

static void manualLegato() {
    for(bool split:{false,true})for(bool reverse:{false,true}){
        Run r;
        r.p->setDocument("ma ma ma");
        r.start();
        r.automate(Legato,1);
        if(split){
            r.automate(ExtInput,.5);
            splitNote(r,1,60,true,5);
            splitNote(r,1,67,true,6);
        }
        splitNote(r,0,60,true,-1);
        for(int i=0;i<20;++i)r.render();
        if(reverse)splitNote(r,0,60,true,-1);
        splitNote(r,0,60,false,-1);
        if(!reverse)splitNote(r,0,60,true,-1);
        r.render();
        assert(r.p->syllablePosition()==2);
        if(!split)r.automate(Mono,1);
        splitNote(r,0,60,true,-1);
        r.render();
        splitNote(r,0,60,false,-1); // old overlapping key
        for(int i=0;i<100;++i)r.render();
        double level=0;
        for(float x:r.l)level+=std::abs(x);
        assert(r.p->syllablePosition()==3 && level>.01);
        splitNote(r,0,60,false,-1);
        for(int i=0;i<150;++i)r.render();
        for(float x:r.l)assert(std::abs(x)<1e-5f);
    }
}

// A hot stereo carrier must retain both its waveform and its gain through
// the host resampler and the five formants at neutral Edge.
static void vt06hfLinearInput() {
    Run quiet(103),hot(103);
    for(auto* run:{&quiet,&hot}){
        run->p->setDocument("a");
        run->start();
        run->automate(Vtrx,jv_vtrx_normalized(JV_VTRX_VT06HF));
        run->automate(ExtInput,1);
        run->automate(Breath,0);
        run->automate(Buzz,.5);
        run->data.inputs=&run->input;
        run->data.numInputs=1;
        run->note();
    }
    double energy=0;
    for(int block=0;block<60;++block){
        for(int i=0;i<256;++i){
            const double t=(256*block+i)/48000.;
            quiet.inL[i]=.125f*std::sin(6.2831853*340*t);
            quiet.inR[i]=.125f*std::sin(6.2831853*1460*t);
            hot.inL[i]=64*quiet.inL[i];
            hot.inR[i]=64*quiet.inR[i];
        }
        quiet.render();hot.render();
        for(int i=0;i<256;++i){
            assert(std::abs(hot.l[i]-64*quiet.l[i])<1e-5f);
            assert(std::abs(hot.r[i]-64*quiet.r[i])<1e-5f);
            energy+=hot.l[i]*hot.l[i]+hot.r[i]*hot.r[i];
        }
    }
    assert(energy>1);
}

static void carriersInEveryMode() {
    for(int mode=0;mode<JV_VTRX_COUNT;++mode) {
        Run base(191),carrier(191),divide(191);
        for(auto* run:{&base,&carrier,&divide}) {
            run->p->setDocument("aaaa");
            run->start();
            run->automate(Vtrx,jv_vtrx_normalized(mode));
        }
        carrier.automate(Carrier,.7);
        divide.automate(Divide,.8);
        for(auto* run:{&base,&carrier,&divide})run->note();
        double carrierDifference=0,divideDifference=0;
        for(int block=0;block<50;++block) {
            base.render();carrier.render();divide.render();
            for(int i=0;i<256;++i) {
                assert(std::isfinite(carrier.l[i]) && std::isfinite(divide.l[i]));
                carrierDifference+=std::abs(carrier.l[i]-base.l[i]);
                divideDifference+=std::abs(divide.l[i]-base.l[i]);
            }
        }
        if (jv_voice_available(mode)) assert(carrierDifference>1 && divideDifference>1);
        else assert(carrierDifference==0 && divideDifference==0);
    }
}

static std::vector<float> renderAfterCh2(int mode, int frames, bool fromCh2, bool mono) {
    Run run(123,mode);
    run.data.processMode=mode;
    assert(run.p->setDocument("a"));
    assert(run.p->setParamNormalized(controlID(ExtInput),fromCh2 ? .5 : 0)==kResultOk);
    assert(run.p->setParamNormalized(controlID(Mono),mono)==kResultOk);
    assert(run.p->setParamNormalized(controlID(Unison),1)==kResultOk);
    assert(run.p->setParamNormalized(controlID(Voices),3./63)==kResultOk);
    run.start();
    run.render();
    const int changeAt=17;
    std::vector<float> output;
    for(int start=0;start<1024;start+=frames) {
        run.data.numSamples=frames;
        ParameterChanges changes;
        if(fromCh2 && start<=changeAt && changeAt<start+frames) {
            int32 queue=0,point=0;
            changes.addParameterData(controlID(ExtInput),queue)->addPoint(changeAt-start,0,point);
        }
        for(int noteAt : {99,151}) {
            if(noteAt<start || noteAt>=start+frames)continue;
            Event note{};
            note.type=Event::kNoteOnEvent;
            note.sampleOffset=noteAt-start;
            note.noteOn.pitch=noteAt==99 ? 60 : 67;
            note.noteOn.velocity=.8f;note.noteOn.noteId=note.noteOn.pitch;
            run.events.addEvent(note);
        }
        run.data.inputParameterChanges=&changes;
        run.render();
        output.insert(output.end(),run.l,run.l+frames);
    }
    return output;
}

int main(){
    voiceTransportStop();
    // Notes after leaving MIDI CH2 use the ordinary patch's Count and Mono,
    // even when automation and both notes arrive in one offline block.
    for(bool mono : {false,true}) {
        const auto ordinary=renderAfterCh2(kRealtime,64,false,mono);
        assert(std::any_of(ordinary.begin(),ordinary.end(),[](float v){return std::abs(v)>.001f;}));
        assert(renderAfterCh2(kRealtime,64,true,mono)==ordinary);
        assert(renderAfterCh2(kOffline,256,true,mono)==ordinary);
    }
    carriersInEveryMode();
    vt06hfLinearInput();
    manualLegato();
    speakPhrase();
    liveSpeakRate();
    speakLineAdvance();
    speakFollowsMidiCh2();
    splitMidiChord();
    splitHostNoteOffAndStop();
    votraxPlayback(44100,64);
    votraxPlayback(48000,127);
    votraxPlayback(96000,256);
    // Empty or whitespace-only selected lines restart the first line on a
    // musical note. Keyswitches and C-1 retain their independent meanings.
    {Run empty;assert(empty.p->setDocument("alpha beta\n\n   "));empty.start();
     Event key{};key.type=Event::kNoteOnEvent;key.noteOn.pitch=2;key.noteOn.velocity=1;empty.events.addEvent(key);empty.render();
     assert(empty.p->currentLine()==2);
     key.noteOn.pitch=12;empty.events.addEvent(key);empty.render();assert(empty.p->currentLine()==2);
     empty.note();empty.render();uint64_t word=empty.p->currentWord();
     assert(empty.p->currentLine()==0 && empty.p->syllablePosition()==1);
     assert(((word>>20)&15)==1 && ((word>>10)&1023)==0 && (word&1023)==5);}
    // CHORDS must start the first word instead of joining a held old-line voice.
    for(double chords:{0.0,.5,1.0}){Run restart;assert(restart.p->setDocument("alpha beta\nz\n"));restart.start();
     restart.p->pick(1);restart.render();restart.note();restart.render();restart.automate(Chords,chords);
     restart.p->pick(2);restart.render();restart.note();restart.render();uint64_t word=restart.p->currentWord();
     assert(restart.p->currentLine()==0 && restart.p->syllablePosition()==1);
     assert(((word>>20)&15)==1 && ((word>>10)&1023)==0 && (word&1023)==5);}
    {Run empty;assert(empty.p->setDocument("\n \n"));empty.start();empty.p->pick(1);empty.render();
     empty.note();empty.render();assert(empty.p->currentLine()==0 && empty.p->syllablePosition()==0);}
    // A standalone = is a jump to line 1, not an empty sung line.
    {Run loop;assert(loop.p->setDocument("a =\nb =\n  =  \nc"));loop.start();
     auto playAndRelease=[&](int id){Event on{};on.type=Event::kNoteOnEvent;on.noteOn.pitch=60;on.noteOn.velocity=.8f;on.noteOn.noteId=id;
        loop.events.addEvent(on);loop.render();for(int i=0;i<15;++i)loop.render();
        Event off{};off.type=Event::kNoteOffEvent;off.noteOff.pitch=60;off.noteOff.noteId=id;loop.events.addEvent(off);loop.render();};
     playAndRelease(1);assert(loop.p->currentLine()==1);
     playAndRelease(2);assert(loop.p->currentLine()==0);
     loop.p->pick(2);loop.render();assert(loop.p->currentLine()==2);
     loop.note();loop.render();assert(loop.p->currentLine()==0 && loop.p->syllablePosition()==1);}
    // Numbered markers jump to the requested line, whether attached to text
    // or alone. Marker cycles are bounded rather than blocking the audio thread.
    {Run jump;assert(jump.p->setDocument("a =3\nb\nc =2\n=12\n\n\n\n\n\n\n\nz"));jump.start();
     auto play=[&](int id){Event on{};on.type=Event::kNoteOnEvent;on.noteOn.pitch=60;on.noteOn.velocity=.8f;on.noteOn.noteId=id;
        jump.events.addEvent(on);jump.render();for(int i=0;i<15;++i)jump.render();
        Event off{};off.type=Event::kNoteOffEvent;off.noteOff.pitch=60;off.noteOff.noteId=id;jump.events.addEvent(off);jump.render();};
     play(1);assert(jump.p->currentLine()==2);play(2);assert(jump.p->currentLine()==1);
     jump.p->pick(3);jump.render();jump.note();jump.render();assert(jump.p->currentLine()==11 && jump.p->syllablePosition()==1);}
    {Run jump;assert(jump.p->setDocument("a =\n=3\nc"));jump.start();
     jump.note();jump.render();for(int i=0;i<15;++i)jump.render();
     Event off{};off.type=Event::kNoteOffEvent;off.noteOff.pitch=60;off.noteOff.noteId=1;jump.events.addEvent(off);jump.render();assert(jump.p->currentLine()==2);}
    {Run cycle;assert(cycle.p->setDocument("=2\n=1"));cycle.start();cycle.note();cycle.render();assert(cycle.p->currentLine()<2);}
    // Inline language markers last only through their line. The displayed
    // language returns to the menu selection on normal and numbered jumps.
    {Run lang;assert(lang.p->setLanguage(5));assert(lang.p->setDocument("#EN a =\na =3\n#FR a"));lang.start();
     auto noteOff=[&](){Event off{};off.type=Event::kNoteOffEvent;off.noteOff.pitch=60;off.noteOff.noteId=1;lang.events.addEvent(off);lang.render();};
     lang.note();lang.render();assert(lang.p->currentLanguage()==2);
     for(int i=0;i<15;++i)lang.render();noteOff();assert(lang.p->currentLine()==1 && lang.p->currentLanguage()==5);
     lang.note();lang.render();assert(lang.p->currentLanguage()==5);
     for(int i=0;i<15;++i)lang.render();noteOff();assert(lang.p->currentLine()==2 && lang.p->currentLanguage()==5);
     lang.note();lang.render();assert(lang.p->currentLanguage()==6);
     lang.p->pick(1);lang.render();assert(lang.p->currentLanguage()==5);
     assert(lang.p->setLanguage(4));lang.render();assert(lang.p->currentLanguage()==4);
     lang.p->pick(0);lang.render();lang.note();lang.render();assert(lang.p->currentLanguage()==2);
     lang.p->pick(1);lang.render();assert(lang.p->currentLanguage()==4);}
    {Run follow;assert(follow.p->setLanguage(5));assert(follow.p->setDocument("#EN a =\na"));follow.start();
     follow.note();follow.render();assert(follow.p->currentLanguage()==2);
     Event next{};next.type=Event::kNoteOnEvent;next.noteOn.pitch=12;next.noteOn.velocity=.8f;follow.events.addEvent(next);follow.render();
     assert(follow.p->currentLine()==1 && follow.p->currentLanguage()==5);}
    assert(plainControl(Shift,controlDefaults[Shift])==2);
    assert(std::abs(plainControl(Release,controlDefaults[Release])-32)<1e-9);
    assert(std::abs(plainControl(PhonemeGlide,0)-1)<1e-12 && plainControl(PhonemeGlide,.5)==100 && plainControl(PhonemeGlide,1)==1000);
    assert(plainControl(Glide,0)==0 && plainControl(Glide,1)==10);
    assert(plainControl(SpeechRate,0)==10 && plainControl(SpeechRate,1)==600 && plainControl(SpeechRate,controlDefaults[SpeechRate])==100);
    assert(normalizedControl(SpeechRate,10)==0 && normalizedControl(SpeechRate,100)==controlDefaults[SpeechRate]);
    assert(plainControl(PitchBendRange,0)==1 && plainControl(PitchBendRange,controlDefaults[PitchBendRange])==2 && plainControl(PitchBendRange,11.0/12)==12 && plainControl(PitchBendRange,1)==24);
    assert(plainControl(MasterVolume,controlDefaults[MasterVolume])==0);
    assert(plainControl(MasterVolume,0)==-60 && plainControl(MasterVolume,1)==12);
    assert(plainControl(FormantTrack,controlDefaults[FormantTrack])==25);
    assert(plainControl(FormantTrack,0)==0 && plainControl(FormantTrack,1)==100);
    assert(plainControl(ModDepth,0)==0 && plainControl(ModDepth,1)==100 && plainControl(ModDepth,controlDefaults[ModDepth])==25);
    assert(std::abs(plainControl(ModRate,controlDefaults[ModRate])-5)<1e-12);
    assert(plainControl(ModRate,0)==.1 && plainControl(ModRate,1)==12);
    // Publish only the latest triggered word, in the original UTF-16 text.
    {Run words;assert(words.p->setLanguage(4));assert(words.p->setDocument(u8"Привет, мир"));words.start();
     words.note();words.render();uint64_t word=words.p->currentWord();
     assert(((word>>20)&15)==1 && ((word>>10)&1023)==0 && (word&1023)==6);
     bool found=false;for(int i=0;i<12 && !found;++i){words.note();words.render();word=words.p->currentWord();found=((word>>10)&1023)==8 && (word&1023)==11;}
     assert(found);words.p->pick(0);words.render();assert(words.p->currentWord()==0);}
    // Copy/paste state must never copy the editor's host handler or any live DSP storage.
    Run a,b,reference;auto* sa=new Spy;auto* sb=new Spy;a.p->setComponentHandler(sa);b.p->setComponentHandler(sb);
    a.p->setDocument("la luna");a.p->setParamNormalized(firstControlID+Shift,.3);
    ResizableMemoryIBStream state;a.p->getState(&state);state.rewind();assert(b.p->setComponentState(&state)==kResultOk);
    state.rewind();assert(reference.p->setEditorState(&state)==kResultOk);
    a.p->gestureBegin(Shift);a.p->gestureValue(Shift,.9);a.p->gestureEnd(Shift);
    assert(sa->changes==1 && sb->changes==0);assert(b.p->control(Shift)==.3);
    a.start();b.start();reference.start();a.note();b.note();reference.note();
    a.automate(Shift,.1);b.render();reference.render();
    for(int k=0;k<200;++k){a.render();b.render();reference.render();for(int i=0;i<256;++i){assert(b.l[i]==reference.l[i]);assert(b.r[i]==reference.r[i]);}}
    assert(b.p->control(Shift)==.3 && reference.p->control(Shift)==.3);
    ParamID bendID=0;assert(a.p->getMidiControllerAssignment(0,3,kPitchBend,bendID)==kResultOk && bendID==4003);
    // CC1 has its own per-channel ID. Moving it must not edit Mod Depth/Rate.
    Run wheeled,unmodulated;auto* wheelSpy=new Spy;wheeled.p->setComponentHandler(wheelSpy);
    ParamID wheelID=0;assert(wheeled.p->getMidiControllerAssignment(0,0,kCtrlModWheel,wheelID)==kResultOk && wheelID==4100);
    ParamID sustainID=0;assert(wheeled.p->getMidiControllerAssignment(0,3,kCtrlSustainOnOff,sustainID)==kResultOk && sustainID==4203);
    assert(wheeled.p->getMidiControllerAssignment(0,16,kCtrlSustainOnOff,sustainID)!=kResultOk);
    // The host's CC64 queue holds a lifted key until the pedal is released.
    Run sustained(222),ordinary(222);
    for(auto* run:{&sustained,&ordinary}){run->p->setDocument("a");run->p->setParamNormalized(firstControlID+Release,0);run->start();run->note();}
    ParameterChanges pedalDown;int32 pedalQueue=0,pedalPoint=0;
    pedalDown.addParameterData(4200,pedalQueue)->addPoint(0,1,pedalPoint);
    sustained.data.inputParameterChanges=&pedalDown;sustained.render();sustained.data.inputParameterChanges=nullptr;ordinary.render();
    Event noteOff{};noteOff.type=Event::kNoteOffEvent;noteOff.noteOff.channel=0;noteOff.noteOff.pitch=60;noteOff.noteOff.noteId=1;
    sustained.events.addEvent(noteOff);ordinary.events.addEvent(noteOff);sustained.render();ordinary.render();
    double heldEnergy=0,releasedEnergy=0;
    for(int k=0;k<30;++k){sustained.render();ordinary.render();if(k>10)for(int i=0;i<256;++i){heldEnergy+=sustained.l[i]*sustained.l[i];releasedEnergy+=ordinary.l[i]*ordinary.l[i];}}
    assert(heldEnergy>.001 && releasedEnergy<1e-8);
    ParameterChanges pedalUp;pedalUp.addParameterData(4200,pedalQueue)->addPoint(0,0,pedalPoint);
    sustained.data.inputParameterChanges=&pedalUp;sustained.render();sustained.data.inputParameterChanges=nullptr;
    double afterPedal=0;for(int k=0;k<30;++k){sustained.render();if(k>10)for(float x:sustained.l)afterPedal+=x*x;}assert(afterPedal<1e-8);
    assert(wheeled.p->getMidiControllerAssignment(0,16,kCtrlModWheel,wheelID)!=kResultOk);
    for(auto* run:{&wheeled,&unmodulated}){run->p->setDocument("aaaa");run->start();run->note();}
    double depth=wheeled.p->control(ModDepth),rate=wheeled.p->control(ModRate);
    ParameterChanges wheelChanges;int32 wheelQueue=0,wheelPoint=0;wheelChanges.addParameterData(wheelID,wheelQueue)->addPoint(0,1,wheelPoint);
    wheeled.data.inputParameterChanges=&wheelChanges;wheeled.render();wheeled.data.inputParameterChanges=nullptr;unmodulated.render();
    double wheelDifference=0;
    for(int k=0;k<150;++k){wheeled.render();unmodulated.render();for(int i=0;i<256;++i)wheelDifference+=std::abs(wheeled.l[i]-unmodulated.l[i]);}
    assert(wheelDifference>.01 && wheelSpy->changes==0);
    assert(wheeled.p->control(ModDepth)==depth && wheeled.p->control(ModRate)==rate);
    wheelSpy->release();
    // Same cloned states processed concurrently must remain independent.
    auto future=std::async(std::launch::async,[&](){std::vector<float> samples;for(int k=0;k<40;++k){b.render();samples.insert(samples.end(),b.l,b.l+256);}return samples;});
    std::vector<float> expected;for(int k=0;k<40;++k){reference.render();expected.insert(expected.end(),reference.l,reference.l+256);}assert(future.get()==expected);
#ifdef _WIN32
    HWND parents[2]{};IPlugView* views[2]{};HWND editors[2]{};
    Run* instances[2]={&a,&b};
    for(int i=0;i<2;++i){parents[i]=CreateWindowExW(0,L"STATIC",L"Two instances",WS_OVERLAPPEDWINDOW,0,0,940,780,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);views[i]=instances[i]->p->createView(ViewType::kEditor);assert(views[i]->attached(parents[i],kPlatformTypeHWND)==kResultOk);editors[i]=FindWindowExW(parents[i],nullptr,L"StimmverkEditorV2",nullptr);assert(editors[i]);}
    int beforeA=sa->changes,beforeB=sb->changes;double oldB=b.p->control(Shift);
    SendMessageW(GetDlgItem(editors[0],2000+Shift),WM_KEYDOWN,VK_UP,0);
    assert(sa->changes==beforeA+1 && sb->changes==beforeB && b.p->control(Shift)==oldB);
    // An unchanged timer tick must not invalidate every knob.
    SendMessageW(editors[0],WM_TIMER,1,0);auto knob=GetDlgItem(editors[0],2000+Shift);ValidateRect(knob,nullptr);
    SendMessageW(editors[0],WM_TIMER,1,0);assert(!GetUpdateRect(knob,nullptr,FALSE));
    for(int i=0;i<2;++i){views[i]->removed();views[i]->release();DestroyWindow(parents[i]);}
#endif
    sa->release();sb->release();
    // Native clock and interpolation: preserve 1kHz and stereo at common host rates.
    for(double rate:{22050.,44100.,48000.,88200.,96000.,192000.}){
        FixedRateStream stream;stream.reset(rate);double energy=0;int crossings=0;float previous=0;
        for(int i=0;i<int(rate);++i){float x=float(std::sin(2*3.141592653589793*1000*i/rate));auto out=stream.tick(x,-x,[](const float* l,const float* r,float* ol,float* orr){std::copy(l,l+JV_BLOCK,ol);std::copy(r,r+JV_BLOCK,orr);});
            assert(std::isfinite(out[0]) && std::abs(out[0]+out[1])<1e-6);if(i>rate*.2){if(previous<=0 && out[0]>0)++crossings;energy+=out[0]*out[0];}previous=out[0];}
        assert(std::abs(crossings-800)<=2);assert(energy/rate>.3);assert(std::abs(double(stream.nativeFrames)-44100)<2*JV_BLOCK);
    }
    // A single sidechain can feed an HF voice and a legacy tract in the same block.
    // At a non-native host rate, limiting before interpolation changes the result.
    {
        FixedRateStream mixed,narrow,wide;
        for(auto* stream:{&mixed,&narrow,&wide})stream->reset(48000.);
        auto passthrough=[](const float* l,const float* r,float* ol,float* orr){
            std::copy_n(l,JV_BLOCK,ol);std::copy_n(r,JV_BLOCK,orr);
        };
        double difference=0;
        for(int i=0;i<2400;++i) {
            float x=float(10*std::sin(.7*i));
            auto a=narrow.tick(x,x,passthrough);
            auto b=wide.tick(x,x,passthrough,true);
            auto both=mixed.tickCarriers(x,x,[](const float* l,const float*,const float*,const float* hfR,float* ol,float* orr){
                std::copy_n(l,JV_BLOCK,ol);std::copy_n(hfR,JV_BLOCK,orr);
            });
            assert(both[0]==a[0] && both[1]==b[1]);
            difference+=std::abs(a[0]-b[1]);
        }
        assert(difference>100);
    }
    // Stereo sidechain replaces voiced excitation only: left-only input must stay left.
    auto* e=jv_create();jv_control(e,ExtInput,1);jv_control(e,Breath,0);jv_control(e,Buzz,1);jv_text(e,"aaaa",2);jv_note_on(e,0,60,100,0,1);
    float il[JV_BLOCK],ir[JV_BLOCK]{},ol[JV_BLOCK],orr[JV_BLOCK];double leftEnergy=0,rightEnergy=0;
    for(int k=0;k<200;++k){for(int i=0;i<JV_BLOCK;++i)il[i]=float(.4*std::sin(2*3.141592653589793*220*(k*JV_BLOCK+i)/JV_SAMPLE_RATE));jv_render_input(e,il,ir,ol,orr);for(int i=0;i<JV_BLOCK;++i){leftEnergy+=ol[i]*ol[i];rightEnergy+=orr[i]*orr[i];}}
    assert(leftEnergy>.001 && rightEnergy<1e-9);
    // Stereo sidechain renders the same LFSR state on both channels.
    jv_reset(e);jv_control(e,ExtInput,1);jv_control(e,Grain,1);jv_text(e,"sh",4);jv_note_on(e,0,60,100,0,1);
    for(int k=0;k<60;++k){jv_render_input(e,ir,ir,ol,orr);for(int i=0;i<JV_BLOCK;++i)assert(ol[i]==orr[i]);}
    // The host's optional stereo aux bus must reach the same carrier path.
    Run routed;routed.p->setDocument("aaaa");routed.p->setParamNormalized(firstControlID+ExtInput,1);routed.p->setParamNormalized(firstControlID+Breath,0);
    SpeakerArrangement stereo=SpeakerArr::kStereo;assert(routed.p->setBusArrangements(&stereo,1,&stereo,1)==kResultOk);
    RoutingInfo routeIn{kAudio,0,-1},routeOut{};
    assert(routed.p->getRoutingInfo(routeIn,routeOut)==kResultTrue && routeOut.mediaType==kAudio && routeOut.busIndex==0 && routeOut.channel==-1);
    routeIn={kEvent,0,0};assert(routed.p->getRoutingInfo(routeIn,routeOut)==kResultTrue && routeOut.mediaType==kAudio);
    routeIn={kAudio,1,0};assert(routed.p->getRoutingInfo(routeIn,routeOut)==kResultFalse);
    routed.data.numInputs=1;routed.data.inputs=&routed.input;routed.start();routed.note();double hostL=0,hostR=0;
    for(int k=0;k<80;++k){for(int i=0;i<256;++i)routed.inL[i]=float(.5*std::sin(2*3.141592653589793*220*(k*256+i)/48000));routed.render();for(int i=0;i<256;++i){hostL+=routed.l[i]*routed.l[i];hostR+=routed.r[i]*routed.r[i];}}
    assert(hostL>.001 && hostR<1e-9);
    // A host supplying the same stereo carrier in offline 64-bit mode must
    // obtain the same voice as a 32-bit real-time render, with irregular blocks.
    Run live(321),offline(321,kOffline,kSample64);
    double dl[256]{},dr[256]{},diL[256]{},diR[256]{};double* dout[]={dl,dr};double* din[]={diL,diR};
    offline.bus.channelBuffers64=dout;offline.input.channelBuffers64=din;offline.data.symbolicSampleSize=kSample64;offline.data.processMode=kOffline;
    for(auto* run:{&live,&offline}){run->p->setDocument("aaaa");run->p->setParamNormalized(firstControlID+ExtInput,1);run->p->setParamNormalized(firstControlID+Breath,0);run->p->setParamNormalized(firstControlID+Squash,.4);
        assert(run->p->setBusArrangements(&stereo,1,&stereo,1)==kResultOk);run->data.numInputs=1;run->data.inputs=&run->input;run->start();run->note();}
    double eLive=0,eOffline=0,difference=0;int frame=0;
    for(int block=0;block<160;++block){int n=block%4==0 ? 31:block%4==1 ? 127:block%4==2 ? 64:256;live.data.numSamples=offline.data.numSamples=n;
        for(int i=0;i<n;++i){float l=float(.3*std::sin(2*3.141592653589793*220*(frame+i)/48000)),r=float(.2*std::sin(2*3.141592653589793*330*(frame+i)/48000));
            live.inL[i]=diL[i]=l;live.inR[i]=diR[i]=r;}
        frame+=n;live.render();offline.render();
        for(int i=0;i<n;++i){eLive+=live.l[i]*live.l[i]+live.r[i]*live.r[i];eOffline+=dl[i]*dl[i]+dr[i]*dr[i];difference+=std::abs(live.l[i]-dl[i])+std::abs(live.r[i]-dr[i]);}}
    assert(eLive>.001 && eOffline>.001 && difference<1e-6);
    jv_reset(e);jv_control(e,ExtInput,1);jv_control(e,Breath,0);jv_text(e,"sa",1);jv_note_on(e,0,60,100,0,1);double hiss=0;
    for(int k=0;k<100;++k){jv_render_input(e,ir,ir,ol,orr);for(float x:ol)hiss+=x*x;}assert(hiss>.001);
    // Release extremes and linear polyphony without automatic gain or saturation.
    for (double release : {0.,1.}) {
        jv_reset(e);jv_control(e,Release,release);jv_text(e,"la",1);
        jv_note_on(e,0,60,127,0,1);
        for(int k=0;k<100;++k)jv_render(e,ol); // reach the held vowel
        jv_note_off(e,0,60,1);
        for(int k=0;k<100;++k)jv_render(e,ol);
        assert(jv_active(e)==(release==1));
    }
    auto* single=jv_create();jv_reset(e);
    for(auto* engine:{e,single}){jv_control(engine,Buzz,.5);jv_control(engine,Breath,0);jv_control(engine,Resonance,1);jv_text(engine,"aaaa",2);}
    jv_note_on(single,0,60,127,0,1);for(int n=0;n<8;++n)jv_note_on(e,0,60,127,n>0,n);
    float referenceMono[JV_BLOCK];double linearEnergy=0;
    for(int k=0;k<200;++k){jv_render(e,ol);jv_render(single,referenceMono);for(int i=0;i<JV_BLOCK;++i){assert(std::isfinite(ol[i]));assert(std::abs(ol[i]-8*referenceMono[i])<1e-6);linearEnergy+=ol[i]*ol[i];}}assert(linearEnergy>.01);
    // Master is after Squash and remains a linear multiplier with either input.
    for(bool external:{false,true})for(bool squash:{false,true}){
        jv_reset(e);jv_reset(single);
        for(auto* engine:{e,single}){jv_control(engine,ExtInput,external);jv_control(engine,Squash,squash);jv_text(engine,"sa",1);jv_note_on(engine,0,60,100,0,1);}
        jv_control(e,MasterVolume,normalizedControl(MasterVolume,-12));
        for(int k=0;k<100;++k){std::fill(il,il+JV_BLOCK,.05f);jv_render_input(e,il,il,ol,orr);jv_render_input(single,il,il,referenceMono,ir);
            if(k)for(int i=0;i<JV_BLOCK;++i)assert(std::abs(ol[i]-referenceMono[i]*std::pow(10.f,-12.f/20))<1e-6);}
    }
    // A silent extra note and its release must never duck the existing vowel.
    for(bool external:{false,true}){
        jv_reset(e);jv_reset(single);
        for(auto* engine:{e,single}){jv_control(engine,Velo,1);jv_control(engine,Buzz,.5);jv_control(engine,Breath,0);jv_control(engine,ExtInput,external);jv_text(engine,"aaaa",2);jv_note_on(engine,0,60,100,0,1);}
        for(int k=0;k<600;++k){if(k==50)jv_note_on(e,0,60,0,1,2);if(k==100)jv_note_off(e,0,60,2);
            for(int i=0;i<JV_BLOCK;++i)il[i]=float(.1*std::sin(2*3.141592653589793*220*(k*JV_BLOCK+i)/JV_SAMPLE_RATE));
            jv_render_input(e,il,il,ol,orr);jv_render_input(single,il,il,referenceMono,ir);for(int i=0;i<JV_BLOCK;++i)assert(ol[i]==referenceMono[i]);}
    }
    jv_destroy(single);
    auto* other=jv_create();jv_reset(e);
    jv_reset(e);jv_reset(other);
    for(auto* engine:{e,other}){jv_control(engine,Buzz,.5);jv_control(engine,Breath,0);jv_text(engine,"aaaa",2);jv_note_on(engine,1,69,100,0,1);}
    jv_bend(e,0,1);
    for(int k=0;k<100;++k){jv_render(e,ol);jv_render(other,orr);for(int i=0;i<JV_BLOCK;++i)assert(ol[i]==orr[i]);}
    jv_control(e,PitchBendRange,1);jv_bend(e,1,1);double bendDifference=0;
    for(int k=0;k<100;++k){jv_render(e,ol);jv_render(other,orr);for(int i=0;i<JV_BLOCK;++i)bendDifference+=std::abs(ol[i]-orr[i]);}assert(bendDifference>.01);
    // Wheel zero and a different MIDI channel leave the carrier bit-identical.
    jv_reset(e);jv_reset(other);
    for(auto* engine:{e,other}){jv_control(engine,Buzz,.5);jv_control(engine,Breath,0);jv_text(engine,"aaaa",2);jv_note_on(engine,2,69,100,0,1);}
    jv_mod_config vibrato;jv_mod_defaults(&vibrato);vibrato.slots[0]={JV_MS_LFO1,JV_CONTROL_COUNT+1,1.0f/12};vibrato.slots[1]={JV_MS_WHEEL,JV_CONTROL_COUNT+2,1};vibrato.lfo_amp[0]=0;vibrato.lfo[0].rate=5;
    jv_mod_configure(e,&vibrato);jv_mod_configure(other,&vibrato);
    for(int k=0;k<100;++k){jv_render(e,ol);jv_render(other,orr);for(int i=0;i<JV_BLOCK;++i)assert(ol[i]==orr[i]);}
    jv_mod_wheel(e,3,1);
    for(int k=0;k<100;++k){jv_render(e,ol);jv_render(other,orr);for(int i=0;i<JV_BLOCK;++i)assert(ol[i]==orr[i]);}
    jv_mod_wheel(e,2,1);double modulationDifference=0;
    for(int k=0;k<200;++k){jv_render(e,ol);jv_render(other,orr);for(int i=0;i<JV_BLOCK;++i){assert(std::isfinite(ol[i]));modulationDifference+=std::abs(ol[i]-orr[i]);}}assert(modulationDifference>.01);
    // A zero matrix amount disables modulation even with the wheel fully raised.
    jv_reset(e);jv_reset(other);
    for(auto* engine:{e,other}){jv_control(engine,Buzz,.5);jv_control(engine,Breath,0);jv_text(engine,"aaaa",2);jv_note_on(engine,0,69,100,0,1);}
    vibrato.slots[0].amount=0;jv_mod_configure(e,&vibrato);jv_mod_configure(other,&vibrato);
    jv_mod_wheel(e,0,1);
    for(int k=0;k<100;++k){jv_render(e,ol);jv_render(other,orr);for(int i=0;i<JV_BLOCK;++i)assert(ol[i]==orr[i]);}
    // LFO 1 rate changes the sound while both notes receive the same full wheel.
    for(auto* engine:{e,other}){jv_reset(engine);jv_control(engine,Buzz,.5);jv_control(engine,Breath,0);jv_text(engine,"aaaa",2);jv_note_on(engine,0,69,100,0,1);jv_mod_wheel(engine,0,1);}
    vibrato.slots[0].amount=1.0f/12;vibrato.lfo[0].rate=1;jv_mod_configure(e,&vibrato);vibrato.lfo[0].rate=10;jv_mod_configure(other,&vibrato);modulationDifference=0;
    for(int k=0;k<200;++k){jv_render(e,ol);jv_render(other,orr);for(int i=0;i<JV_BLOCK;++i)modulationDifference+=std::abs(ol[i]-orr[i]);}assert(modulationDifference>.01);
    // Mono cuts previous release tails; old Note Off cannot release the new note.
    jv_reset(e);jv_text(e,"la luna",2);jv_control(e,Mono,1);jv_control(e,Release,1);
    jv_note_on(e,0,60,100,0,1);for(int k=0;k<20;++k)jv_render(e,ol);jv_note_off(e,0,60,1);assert(jv_active(e)==1);
    jv_note_on(e,0,62,100,0,2);assert(jv_active(e)==1);jv_control(e,Release,0);jv_note_off(e,0,60,1);
    for(int k=0;k<100;++k)jv_render(e,ol);assert(jv_active(e)==1);
    jv_note_on(e,0,65,100,1,3);assert(jv_active(e)==1);jv_note_off(e,0,62,2);
    for(int k=0;k<100;++k)jv_render(e,ol);assert(jv_active(e)==1);
    // Enabling Mono during polyphonic release retains just the latest note.
    jv_reset(e);jv_text(e,"la",2);for(int n=0;n<3;++n)jv_note_on(e,0,60+n,100,n>0,n);assert(jv_active(e)==3);
    jv_control(e,Mono,1);assert(jv_active(e)==1);
    // With Unison, Mono keeps one complete stack, not one oscillator.
    jv_reset(e);jv_text(e,"la",2);jv_control(e,Mono,1);jv_control(e,Unison,1);jv_control(e,Voices,3.0/63);jv_control(e,Release,1);
    jv_note_on(e,0,60,100,0,1);assert(jv_active(e)==4);jv_note_off(e,0,60,1);
    jv_note_on(e,0,62,100,0,2);assert(jv_active(e)==4);jv_control(e,Release,0);jv_note_off(e,0,60,1);
    for(int k=0;k<100;++k)jv_render(e,ol);assert(jv_active(e)==4);
    jv_destroy(other);
    jv_destroy(e);
    std::cout<<"PASS: instance isolation, fixed clock, stereo carrier, release, linear manual gain, per-channel CC1 sine vibrato and independent depth/rate\n";
}
