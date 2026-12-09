/* SPDX-License-Identifier: GPL-3.0-only */
#include "PhonemeLine.h"
#include "VoiceEngine.h"
#include "VoiceData.h"
#include "VoiceParameters.h"
#include "ModulationParameters.h"
#include "EditorLayout.h"
#include "FixedRateStream.h"
#include "TransportTracker.h"
#include "Version.h"
#ifdef STIMMVERK_USE_VSTGUI
#include "EditorVstGui.h"
#include "vstgui/lib/cframe.h"
#include "vstgui/lib/cfileselector.h"
#include "public.sdk/source/common/openurl.h"
#include "vstgui/lib/cdrawcontext.h"
#include "vstgui/lib/cvstguitimer.h"
#include "vstgui/lib/vstguiinit.h"
#include "vstgui/lib/platform/iplatformframe.h"
#include "vstgui/lib/platform/iplatformframecallback.h"
#include "vstgui/lib/controls/coptionmenu.h"
#include "public.sdk/source/main/moduleinit.h"
#endif
#include "pluginterfaces/base/ustring.h"
#include "public.sdk/source/vst/vstsinglecomponenteffect.h"
#include "public.sdk/source/main/pluginfactory.h"
#include "public.sdk/source/common/pluginview.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#endif

#ifdef STIMMVERK_EXT_INPUT_TRACE
#include "ExtInputTrace.h"
#endif

using namespace Steinberg;
using namespace Steinberg::Vst;
namespace voice {
static_assert(std::size(controlNames)==JV_CONTROL_COUNT,"Each voice control index needs a name");
static constexpr uint32_t stateVersion=31;
static constexpr ParamID oldAttackSv02ID=57; // Outside the modulation destination table.
// Keep the original ten low bits of each offset. The eight previously unused
// bits cover longer editable phoneme spellings without growing the atomic.
static uint64_t packWord(uint32_t version,int row,unsigned first,unsigned last) {
    return (uint64_t(version)<<32)|(uint64_t(last>>10)<<28)|(uint64_t(first>>10)<<24)|
           (uint64_t(row+1)<<20)|((first&1023u)<<10)|(last&1023u);
}
static unsigned wordFirst(uint64_t value){return ((value>>10)&1023)|(((value>>24)&15)<<10);}
static unsigned wordLast(uint64_t value){return (value&1023)|(((value>>28)&15)<<10);}
static_assert(phonemeTextLimit<(1u<<14));
static const FUID classID(0xDE65771B,0xCC4146B0,0xAEF5B79D,0x83C3AE45);
static std::atomic<uint32_t> noiseSerial{0x2545F491u};
class Plugin;
#if defined(_WIN32) && !defined(STIMMVERK_USE_VSTGUI)
class View : public CPluginView {
    Plugin& owner;
    HWND window=nullptr,language=nullptr,linePick=nullptr,status=nullptr,text=nullptr,unison=nullptr,mono=nullptr,newspeak=nullptr,external=nullptr,velo=nullptr,sub=nullptr,legato=nullptr,bendRange=nullptr,glideDirection=nullptr;
    HWND knobs[controlCount]{};
    HFONT font=nullptr;
    HINSTANCE module=nullptr;
    bool loading=false;
    uint64_t seenWord=~uint64_t{0};
    int dragging=-1,dragY=0;double dragStart=0;
    uint32_t seenRevision=0;
    std::array<double,controlCount> lastDrawn{};
    static LRESULT CALLBACK proc(HWND,UINT,WPARAM,LPARAM);
    static LRESULT CALLBACK knobProc(HWND,UINT,WPARAM,LPARAM);
    void refresh();void command(int,int);void paintKnob(HWND,int);
public:
    explicit View(Plugin&);
    ~View() override;
    tresult PLUGIN_API isPlatformTypeSupported(FIDString type) override {return std::strcmp(type,kPlatformTypeHWND)==0 ? kResultTrue:kResultFalse;}
    tresult PLUGIN_API attached(void*,FIDString) override;
    tresult PLUGIN_API removed() override;
};
#endif

class VoiceParameter : public RangeParameter {
    int index;
    const std::atomic<double>* currentValue;
public:
    explicit VoiceParameter(int i,const std::atomic<double>* current):RangeParameter(STR16(""),controlID(i),nullptr,
        i==PhonemeGlide ? 1 : i==Smear || i==Zerfall ? -100 : i==ModRate ? .1 : i==MasterVolume ? -60 : i==Shift || i==Hiss ? -12 : i==SpeechRate ? 10 : i==Voices || i==Release ? 1 : i==PitchBendRange ? 1 : 0,
        i==PhonemeGlide ? 1000 : i==Glide ? 10 : i==GlideDirection || i==Chords ? 2 : i==ModDepth ? 100 : i==ModRate || i==MasterVolume || i==Shift || i==Hiss ? 12 : i==SpeechRate ? 600 : i==Detune ? 100 : i==Legato || i==Unison || i==Unison2 || i==Unison3 || i==UnisonModels || i==ExtInput || i==Mono || i==Newspeak || i==Velo || i==Sub ? 1 : i==Voices ? 64 : i==Release ? 10000 : i==PitchBendRange ? 24 : 100,
        displayPlainControl(i,controlDefaults[i]),i==GlideDirection || i==Chords ? 2 : i==Legato || i==Unison || i==Unison2 || i==Unison3 || i==UnisonModels || i==ExtInput || i==Mono || i==Newspeak || i==Velo || i==Sub ? 1 : i==Voices ? 63 : i==PitchBendRange ? 12 : 0),index(i),currentValue(current) {
        UString(info.title,128).fromAscii(layout::displayName(i));
        UString(info.units,128).fromAscii(i==Glide ? "s" : i==ModRate ? "Hz" : i==MasterVolume ? "dB" : i==Shift || i==Hiss ? "st" : i==Detune || i==ModDepth ? "ct" : i==Release ? "ms" : i==PitchBendRange ? "st" : i==GlideDirection ? "" : i==Voices || i==Legato || i==Unison || i==Unison2 || i==Unison3 || i==UnisonModels || i==ExtInput || i==Mono || i==Newspeak || i==Velo || i==Sub || i==Chords ? "" : "%");
        setPrecision(i==Glide ? 2 : i==GlideDirection ? 0 : i==Shift || i==Hiss || i==Legato || i==Unison || i==Unison2 || i==Unison3 || i==UnisonModels || i==ExtInput || i==Mono || i==Newspeak || i==Velo || i==Sub || i==Chords || i==Voices || i==Release || i==PitchBendRange ? 0:1);
        info.defaultNormalizedValue=controlDefaults[i];setNormalized(controlDefaults[i]);
    }
    ParamValue toPlain(ParamValue n) const override {return displayPlainControl(index,n);}
    ParamValue toNormalized(ParamValue p) const override {return displayNormalizedControl(index,p,currentValue ? currentValue->load():getNormalized());}
};

class OscGainParameter : public RangeParameter {
    const std::atomic<double>& model;
public:
    explicit OscGainParameter(const std::atomic<double>& profile)
        : RangeParameter(STR16("OSC GAIN"),modParamBase+oscGainParam,STR16("dB"),-24,12,-6),model(profile) {
        setPrecision(1);
    }
    ParamValue toPlain(ParamValue n) const override {return jv_osc_gain_db(jv_vtrx_index(model.load()),n);}
    ParamValue toNormalized(ParamValue db) const override {return std::clamp(jv_osc_gain_normalized(jv_vtrx_index(model.load()),db),0.,1.);}
};

class Plugin : public SingleComponentEffect, public IMidiMapping {
public:
    static FUnknown* create(void*) { return static_cast<IComponent*>(new Plugin); }
    explicit Plugin(uint32_t seed=0) : engine(jv_create()) {
        appliedControls.fill(-1);
        if(engine)jv_seed(engine,seed ? seed : noiseSerial.fetch_add(0x9E3779B9u));
        for(int i=0;i<controlCount;++i)controls[i].store(controlDefaults[i]);
        for(int i=0;i<modParamCount;++i)modParams[i].store(modDefault(i));
        makeLine("eins zwei drei vier fuenf sechs sieben acht",5,bank.lines[0]);
        if (!commitLyrics(bank,phonemes)) throw std::bad_alloc();
        {
            std::lock_guard<std::mutex> lock(instancesMutex);
            instances.push_back(this);
        }
        refreshVoiceScores();
    }
    ~Plugin() override {
#ifdef STIMMVERK_EXT_INPUT_TRACE
        trace.flush(processSetup.processMode,processSetup.sampleRate);
#endif
        std::lock_guard<std::mutex> lock(instancesMutex);
        instances.erase(std::find(instances.begin(),instances.end(),this));
        jv_destroy(engine);
    }
    static void refreshVoiceScores() {
        std::lock_guard<std::mutex> lock(instancesMutex);
        for (auto* p : instances) {
            std::lock_guard<std::mutex> bankLock(p->mutex);
            if (p->scoreDataMask!=voiceDataMask()) p->commitLyrics(p->bank,p->phonemes);
        }
    }
    tresult PLUGIN_API queryInterface(const TUID id,void** obj) override {
        if (FUnknownPrivate::iidEqual(id,IMidiMapping::iid)) { *obj=static_cast<IMidiMapping*>(this);addRef();return kResultOk; }
        return SingleComponentEffect::queryInterface(id,obj);
    }
    uint32 PLUGIN_API addRef() override { return SingleComponentEffect::addRef(); }
    uint32 PLUGIN_API release() override { return SingleComponentEffect::release(); }
    tresult PLUGIN_API initialize(FUnknown* context) override {
        auto r=SingleComponentEffect::initialize(context); if(r!=kResultOk)return r;
        if(!engine)return kOutOfMemory;
        processContextRequirements.needTransportState();processContextRequirements.needTempo();
        addAudioOutput(STR16("Stereo output"),SpeakerArr::kStereo);
        addAudioInput(STR16("Sidechain"),SpeakerArr::kStereo,kAux,0);
        addEventInput(STR16("MIDI input"),16);
        parameters.addParameter(STR16("Text line"),nullptr,lineCount-1,0,ParameterInfo::kCanAutomate,1);
        for(int i=0;i<controlCount;++i){
            if(retiredControl(i))continue;
            if(i == ExtInput) {
                auto* modes = new StringListParameter(STR16("Ext. input"),controlID(i));
                modes->appendString(STR16("Off"));
                modes->appendString(STR16("MIDI CH2"));
                modes->appendString(STR16("Audio"));
                parameters.addParameter(modes);
            } else if(i == Newspeak) {
                auto* modes = new StringListParameter(STR16("Text mode"),controlID(i));
                modes->appendString(STR16("Off"));
                modes->appendString(STR16("SPEAK Human"));
                modes->appendString(STR16("SPEAK Robot"));
                modes->appendString(STR16("NEWSPEAK"));
                parameters.addParameter(modes);
            } else if(i == Vtrx) {
                auto* modes = new StringListParameter(STR16("VTRX"),controlID(i));
                for (const char* name : vtrxProfileNames) {
                    String128 label{};
                    UString(label,128).fromAscii(name);
                    modes->appendString(label);
                }
                modes->setNormalized(controlDefaults[Vtrx]);
                modes->getInfo().defaultNormalizedValue = controlDefaults[Vtrx];
                parameters.addParameter(modes);
            } else parameters.addParameter(new VoiceParameter(i,&controls[i]));
        }
        parameters.addParameter(STR16("old attack sv02"),nullptr,1,0,ParameterInfo::kIsHidden,oldAttackSv02ID);
        for(int ch=0;ch<16;++ch) for(int cc : {120,123})
            parameters.addParameter(STR16("MIDI panic"),nullptr,0,0,ParameterInfo::kIsHidden,100+ch*128+cc);
        for(int ch=0;ch<16;++ch)parameters.addParameter(STR16("Pitch bend"),nullptr,0,.5,ParameterInfo::kIsHidden,4000+ch);
        for(int ch=0;ch<16;++ch)parameters.addParameter(STR16("Mod wheel"),nullptr,0,0,ParameterInfo::kIsHidden,4100+ch);
        for(int ch=0;ch<16;++ch)parameters.addParameter(STR16("Sustain pedal"),nullptr,0,0,ParameterInfo::kIsHidden,4200+ch);
        for(int ch=0;ch<16;++ch)parameters.addParameter(STR16("Expression"),nullptr,0,1,ParameterInfo::kIsHidden,4300+ch);
        for(int ch=0;ch<16;++ch)parameters.addParameter(STR16("Aftertouch"),nullptr,0,0,ParameterInfo::kIsHidden,4400+ch);
        for(int i=0;i<modParamCount;++i){
            char name[64];
            if(i<24)std::snprintf(name,sizeof name,"Matrix %d %s",i/3+1,i%3==0 ? "Source":i%3==1 ? "Destination":"Amount");
            else if(i<34){int n=i-24;static const char* names[]={"Rate","Sync","Wave","Delay","Fade"};std::snprintf(name,sizeof name,"LFO %d %s",n/5+1,names[n%5]);}
            else if(i<42){int n=i-34;static const char* names[]={"Attack","Decay","Sustain","Release"};std::snprintf(name,sizeof name,"ENV %d %s",n/4+1,names[n%4]);}
            else if(i<47){static const char* names[]={"Rate","Sync","Wave","Delay","Fade"};std::snprintf(name,sizeof name,"LFO 3 %s",names[i-42]);}
            else if(i==tuningParam)std::snprintf(name,sizeof name,"Tune");
            else if(i<lfoDecoupleBase)std::snprintf(name,sizeof name,"LFO %d Amp",i-lfoAmpBase+1);
            else if(i<lfo3AudioRate)std::snprintf(name,sizeof name,"LFO %d Decouple",i-lfoDecoupleBase+1);
            else if(i==formantAdjust)std::snprintf(name,sizeof name,"Formant Adjust");
            else if(i==transposeParam)std::snprintf(name,sizeof name,"Transpose");
            else if(i==oscGainParam)std::snprintf(name,sizeof name,"OSC GAIN");
            else if(i>=lfoRestartBase)std::snprintf(name,sizeof name,"LFO %d Restart",i-lfoRestartBase+1);
            else std::snprintf(name,sizeof name,i==lfo3AudioRate ? "LFO 3 Audio Rate":"LFO 3 KB Track");
            TChar title[128]{};UString(title,128).fromAscii(name);
            if(i==transposeParam) {
                auto* transpose=new RangeParameter(title,modParamBase+i,STR16("st"),-12,12,0,24);
                transpose->setPrecision(0);
                parameters.addParameter(transpose);
            } else if(i==oscGainParam) {
                parameters.addParameter(new OscGainParameter(controls[Vtrx]));
            } else parameters.addParameter(title,nullptr,modSteps(i),modDefault(i),ParameterInfo::kCanAutomate,modParamBase+i);
        }
        return kResultOk;
    }
    tresult PLUGIN_API getMidiControllerAssignment(int32 bus,int16 channel,CtrlNumber cc,ParamID& id) override {
        if(bus==0 && channel>=0 && channel<16 && cc==kPitchBend){id=4000+channel;return kResultOk;}
        if(bus==0 && channel>=0 && channel<16 && cc==kCtrlModWheel){id=4100+channel;return kResultOk;}
        if(bus==0 && channel>=0 && channel<16 && cc==kCtrlSustainOnOff){id=4200+channel;return kResultOk;}
        if(bus==0 && channel>=0 && channel<16 && cc==kCtrlExpression){id=4300+channel;return kResultOk;}
        if(bus==0 && channel>=0 && channel<16 && cc==kAfterTouch){id=4400+channel;return kResultOk;}
        if(bus!=0 || channel<0 || channel>=16 || (cc!=120 && cc!=123))return kResultFalse;
        id=100+channel*128+cc;return kResultOk;
    }
    tresult PLUGIN_API getRoutingInfo(RoutingInfo& in,RoutingInfo& out) override {
        if(in.busIndex!=0 || in.channel < -1)return kResultFalse;
        if(in.mediaType==kEvent){if(in.channel>=16)return kResultFalse;}
        else if(in.mediaType==kAudio){auto* bus=static_cast<AudioBus*>(audioInputs.at(0).get());
            if(!bus || in.channel>=SpeakerArr::getChannelCount(bus->getArrangement()))return kResultFalse;}
        else return kResultFalse;
        out.mediaType=kAudio;out.busIndex=0;out.channel=-1;
        return kResultTrue;
    }
    tresult PLUGIN_API activateBus(MediaType type,BusDirection dir,int32 index,TBool state) override {
        auto result=SingleComponentEffect::activateBus(type,dir,index,state);
        if(result==kResultOk && type==kAudio && dir==kInput && index==0) sidechainActive=state ? 1:0;
        return result;
    }
    tresult PLUGIN_API setBusArrangements(SpeakerArrangement* in,int32 ni,SpeakerArrangement* out,int32 no) override {
        if(no!=1 || !out || out[0]!=SpeakerArr::kStereo || ni<0 || ni>1)return kResultFalse;
        if(ni && (!in || (in[0]!=SpeakerArr::kStereo && in[0]!=SpeakerArr::kMono)))return kResultFalse;
        if(ni)static_cast<AudioBus*>(audioInputs.at(0).get())->setArrangement(in[0]);
        return kResultOk;
    }
    tresult PLUGIN_API canProcessSampleSize(int32 size) override {
        return size==kSample32 || size==kSample64 ? kResultTrue : kResultFalse;
    }
    tresult PLUGIN_API setupProcessing(ProcessSetup& s) override {
        if(!std::isfinite(s.sampleRate) || s.sampleRate<8000 || s.sampleRate>384000)return kInvalidArgument;
        jv_output_rate(engine,s.sampleRate);
#ifdef STIMMVERK_EXT_INPUT_TRACE
        trace.flush(processSetup.processMode,processSetup.sampleRate);
#endif
        stream.reset(s.sampleRate);return SingleComponentEffect::setupProcessing(s);
    }
    tresult PLUGIN_API setActive(TBool active) override {
        if(active) {
            appliedControls.fill(-1);
            transport.reset();jv_reset(engine);modApplied=0;stream.reset(processSetup.sampleRate);held.fill(0);clearSplit();
            appliedRevision=0;syncBank();selectLine(selected.load());
            for(int i=0;i<controlCount;++i)applyEngineControl(i,controls[i].load());
        } else {
            jv_panic(engine);
#ifdef STIMMVERK_EXT_INPUT_TRACE
            trace.flush(processSetup.processMode,processSetup.sampleRate);
#endif
        }
        return kResultOk;
    }
    tresult PLUGIN_API setProcessing(TBool state) override {
#ifdef STIMMVERK_EXT_INPUT_TRACE
        if(state) ++trace.starts; else ++trace.stops;
#endif
        if(!state){transport.reset();jv_panic(engine);stream.reset(processSetup.sampleRate);held.fill(0);clearSplit();requestedLine.store(-1);selectLine(0);}
        return kResultOk;
    }
    uint32 PLUGIN_API getLatencySamples() override {return FixedRateStream::latency(processSetup.sampleRate);}
    uint32 PLUGIN_API getTailSamples() override {return uint32_t(processSetup.sampleRate*(.4+2*plainControl(Release,controls[Release].load())/1000));}
    tresult PLUGIN_API process(ProcessData& data) override {
        syncBank();
        updateSplitMode(controls[ExtInput].load());
        if(data.processContext && (data.processContext->state & ProcessContext::kTempoValid))jv_mod_tempo(engine,data.processContext->tempo);
        jv_set_old_attack_sv02(engine,oldAttackSv02.load());
        syncModulation();
        auto transportAction=transport.observe(data.processContext,data.numSamples);
        if(speakResetRequested.exchange(false) || !speakMode() ||
           transportAction==TransportTracker::Action::Stopped)jv_speak_stop(engine);
        int request=requestedLine.exchange(-1);
        if (transportAction == TransportTracker::Action::Stopped) {
            jv_transport_stop(engine);
            held.fill(0);
            clearSplit();
        }
        if(transportAction==TransportTracker::Action::FirstLine || transportAction==TransportTracker::Action::Stopped)selectLine(0);
        else if(request>=0)selectLine(request);
        else if(transportAction==TransportTracker::Action::RestartLine)selectLine(selected.load());
        jv_restore_voice_settings(engine);
        for(int i=0;i<controlCount;++i)applyEngineControl(i,controls[i].load());
        if(data.numSamples<=0 || data.numOutputs<1 || !data.outputs || data.outputs[0].numChannels<2) {
            if(data.inputParameterChanges)for(int i=0;i<data.inputParameterChanges->getParameterCount();++i){
                auto* q=data.inputParameterChanges->getParameterData(i);if(!q)continue;
                ParamValue v=0;int32 offset=0,n=q->getPointCount();
                if(n && q->getPoint(n-1,offset,v)==kResultOk)applyParameter(q->getParameterId(),v);
            }
            return kResultOk;
        }
        auto* events=data.inputEvents; int count=events ? events->getEventCount():0, evIndex=0;
        Event ev{}; bool has=events && count>0 && events->getEvent(0,ev)==kResultOk;
        struct Change {IParamValueQueue* queue;int next=0,count=0;int32 offset=0;ParamValue value=0;bool ready=false;};
        std::array<Change,256> changes{};int nChanges=0;
        if(data.inputParameterChanges) for(int i=0;i<data.inputParameterChanges->getParameterCount() && nChanges<int(changes.size());++i) {
            auto* q=data.inputParameterChanges->getParameterData(i);if(!q)continue;
            auto& c=changes[nChanges++];c.queue=q;c.count=q->getPointCount();
            c.ready=c.count>0 && q->getPoint(0,c.offset,c.value)==kResultOk;
        }
        std::array<LegatoOff,128> offs;
        uint64 silentChannels=3;
        // A connected channel remains a valid sample buffer even when the host
        // supplies its optional silence hint. Cache addresses once per callback.
        const float* input32[2]{};
        const double* input64[2]{};
        if(sidechainActive!=0 && data.numInputs>0 && data.inputs && data.inputs[0].numChannels>0) {
            const auto& bus=data.inputs[0];
            for(int ch=0;ch<2;++ch) {
                int c=std::min(ch,int(bus.numChannels)-1);
                // Preserve legacy hosts which supply an input without activateBus.
                if(sidechainActive<0 && (bus.silenceFlags & (uint64(1)<<c)))continue;
                if(data.symbolicSampleSize==kSample32 && bus.channelBuffers32)input32[ch]=bus.channelBuffers32[c];
                if(data.symbolicSampleSize==kSample64 && bus.channelBuffers64)input64[ch]=bus.channelBuffers64[c];
            }
        }
#ifdef STIMMVERK_EXT_INPUT_TRACE
        auto& pass=trace.block(data,sidechainActive,controls[ExtInput].load()>=.75);
#endif
        for(int sample=0;sample<data.numSamples;++sample) {
            for(int j=0;j<nChanges;++j) {
                auto& c=changes[j];
                while(c.ready && c.offset<=sample) {
                    applyParameter(c.queue->getParameterId(),c.value);
                    ++c.next;c.ready=c.next<c.count && c.queue->getPoint(c.next,c.offset,c.value)==kResultOk;
                }
            }
            bool chord=false;
            const bool speak=speakMode();
            NoteOnEvent phraseNote{};
            bool startPhrase=false, refreshPhrasePitch=false;
            int offCount=0, offIndex=0;
            const bool legato=controls[Legato].load()>=.5 && controls[Newspeak].load()<.25 &&
                              controls[ExtInput].load()<.75;
            // Collect releases at this sample before matching incoming notes. Hosts
            // may put either edge first, including when repeating one pitch.
            if(legato && has && ev.sampleOffset<=sample){
                for(int i=evIndex;i<count && offCount<int(offs.size());++i){
                    Event edge{};
                    if(events->getEvent(i,edge)!=kResultOk || edge.sampleOffset>sample)break;
                    if(edge.busIndex!=0)continue;
                    NoteOffEvent off{};
                    if(edge.type==Event::kNoteOffEvent)off=edge.noteOff;
                    else if(edge.type==Event::kNoteOnEvent && edge.noteOn.velocity<=0){
                        off.channel=edge.noteOn.channel;off.pitch=edge.noteOn.pitch;off.noteId=edge.noteOn.noteId;
                    }else continue;
                    if(off.pitch<=12 || off.pitch>=128 || off.channel<0 || off.channel>=16 ||
                       (splitMode && off.channel!=0) || (!splitMode && off.channel==1 && controls[Mono].load()>=.5))continue;
                    offs[offCount++]={off,i,consumeRetired(off)};
                }
            }
            while(has && ev.sampleOffset<=sample) {
                if(ev.busIndex==0) {
                    /* MIDI note-on with zero velocity is a note-off. */
                    if(ev.type==Event::kNoteOnEvent && ev.noteOn.velocity<=0){
                        auto note=ev.noteOn;
                        ev.type=Event::kNoteOffEvent;
                        ev.noteOff.channel=note.channel;ev.noteOff.pitch=note.pitch;ev.noteOff.noteId=note.noteId;
                    }
                    if(ev.type==Event::kNoteOnEvent) {
                        auto& n=ev.noteOn;
                        bool split=controls[ExtInput].load()>=.25 && controls[ExtInput].load()<.75;
                        if(speak && split && n.channel==1 && n.pitch>=0 && n.pitch<128) {
                            refreshPhrasePitch|=splitKeyOn(n.pitch,n.noteId,false);
                        } else if(speak) {
                            if(split && n.channel!=0) {
                                // CH1 controls the phrase in MIDI CH2 mode.
                            } else if(n.pitch>=0 && n.pitch<lineCount)selectLine(n.pitch);
                            else if(n.pitch>12 && n.pitch<128 && n.channel>=0 && n.channel<16 &&
                                    (!startPhrase || n.pitch<phraseNote.pitch ||
                                     (n.pitch==phraseNote.pitch && n.channel<phraseNote.channel))) {
                                phraseNote=n;
                                startPhrase=true;
                            }
                        } else if(split && n.channel==1 && n.pitch>=0 && n.pitch<128){splitKeyOn(n.pitch,n.noteId); }
                        else if(split && n.channel!=0){}
                        else if(n.channel==1 && controls[Mono].load()>=.5 && n.pitch>=0 && n.pitch<128){jv_note_on(engine,n.channel,n.pitch,int(n.velocity*127+.5f),false,n.noteId);}
                        else if(n.pitch<lineCount && n.pitch>=0)selectLine(n.pitch);
                        else if(n.pitch==12){
                            if(isJumpOnlyLine(rt.selected)){selectLine(resolveJump(rt.selected));jv_follow_new_line(engine);}
                            else if(autoAdvanceRequested() && jv_follow_at_end(engine)){advanceLine();jv_follow_new_line(engine);}
                            else jv_follow(engine);
                            publishWord();}
                        else if(n.pitch<128 && n.pitch>12 && n.channel>=0 && n.channel<16) {
                            bool restartedEmpty=false;
                            if(isBlankLine(rt.selected)){selectLine(0);restartedEmpty=true;}
                            if(isJumpOnlyLine(rt.selected))selectLine(resolveJump(rt.selected));
                            if(!chord && !jv_chords_joining(engine) && autoAdvanceRequested() && jv_line_finished(engine))advanceLine();
                            if(isBlankLine(rt.selected)){
                                selectLine(0);restartedEmpty=true;
                                if(isJumpOnlyLine(rt.selected))selectLine(resolveJump(rt.selected));
                            }
                            if(rt.lines[rt.selected].sung[0] && !isBlankLine(rt.selected)) {
                                int velocity=std::clamp(int(n.velocity*127+0.5f),1,127);
                                // An explicit restart must not join a held voice
                                // from the previous line when CHORDS is enabled.
                                if(restartedEmpty)jv_control(engine,Chords,0);
                                bool joined=legato && continueNote(n,velocity,chord,offs.data(),offCount);
                                if(!joined && split)splitNoteOn(n.pitch,n.noteId,velocity);
                                else if(!joined)jv_note_on(engine,n.channel,n.pitch,velocity,restartedEmpty ? false:chord,n.noteId);
                                if(restartedEmpty)jv_control(engine,Chords,controls[Chords].load());
                                publishWord();
                                chord=true;
                            }
                        }
                    } else if(ev.type==Event::kNoteOffEvent) {
                        auto& n=ev.noteOff;
                        bool split=controls[ExtInput].load()>=.25 && controls[ExtInput].load()<.75;
                        if(offIndex<offCount && offs[offIndex].index==evIndex)++offIndex;
                        else if(consumeRetired(n)){}
                        else if(split && n.channel==1 && n.pitch>=0 && n.pitch<128) {
                            const bool changed=splitKeyOff(n.pitch,n.noteId,!speak);
                            refreshPhrasePitch|=speak && changed;
                        } else if(speak && (!split || n.channel==0) && n.pitch>12 && n.pitch<128) {
                            // The winning Note On is deferred until all events at this sample arrive.
                            if(startPhrase && n.channel==phraseNote.channel && n.pitch==phraseNote.pitch &&
                               (n.noteId<0 || n.noteId==phraseNote.noteId)) {
                                startPhrase=false;
                                jv_speak_stop(engine);
                            }
                            if(split)splitNoteOff(n.pitch,n.noteId);
                            jv_note_off(engine,n.channel,n.pitch,n.noteId);
                            publishSpeakWord();
                        } else if(split && n.channel==0 && n.pitch>12 && n.pitch<128){
                            splitNoteOff(n.pitch,n.noteId);
                            if(!speak && !jv_held_notes(engine) && autoAdvanceRequested() && jv_line_finished(engine))advanceLine();
                        }
                        else if(!split && n.pitch>=0 && n.pitch<128 && ((n.channel==1 && controls[Mono].load()>=.5) || n.pitch>12)){jv_note_off(engine,n.channel,n.pitch,n.noteId);
                            if(!speak && !jv_held_notes(engine) && autoAdvanceRequested() && jv_line_finished(engine))advanceLine();}
                    } else if(ev.type==Event::kPolyPressureEvent) {
                        auto& p=ev.polyPressure;jv_mod_poly_pressure(engine,p.channel,p.pitch,p.noteId,p.pressure);
                    }
                }
                ++evIndex;has=evIndex<count && events->getEvent(evIndex,ev)==kResultOk;
            }
            for(int i=0;i<offCount;++i)if(!offs[i].used){
                const auto& n=offs[i].note;
                if(splitMode)splitNoteOff(n.pitch,n.noteId);
                else jv_note_off(engine,n.channel,n.pitch,n.noteId);
                if(!jv_held_notes(engine) && autoAdvanceRequested() && jv_line_finished(engine))advanceLine();
            }
            if(startPhrase) {
                jv_speak_play(engine,selectSpeakScore(),controls[Newspeak].load()==speakValue,speakRate(),
                               phraseNote.channel,phraseNote.pitch,
                               std::clamp(int(phraseNote.velocity*127+.5f),1,127),phraseNote.noteId);
                publishSpeakWord();
                refreshPhrasePitch|=splitMode;
            }
            if(refreshPhrasePitch)splitRefresh(startPhrase);
            float input[2];
            for(int ch=0;ch<2;++ch)
                input[ch]=input32[ch] ? input32[ch][sample] : input64[ch] ? float(input64[ch][sample]) : 0.f;
#ifdef STIMMVERK_EXT_INPUT_TRACE
            for(int ch=0;ch<2;++ch) {
                pass.input[ch]=std::max(pass.input[ch],std::abs(input[ch]));
                if(input[ch]!=0 && ch<data.inputs[0].numChannels && (data.inputs[0].silenceFlags & (uint64(1)<<ch)))
                    ++pass.nonzeroFlagged[ch];
            }
#endif
            auto value=stream.tickCarriers(input[0],input[1],[&](const float* l,const float* r,
                    const float* hfL,const float* hfR,float* outL,float* outR) {
#ifdef STIMMVERK_EXT_INPUT_TRACE
                pass.native(l,r,hfL,hfR);
#endif
                jv_render_carriers(engine,l,r,hfL,hfR,outL,outR);
                if(speak) {
                    if(jv_speak_at_line_end(engine) && speakLine==rt.selected && autoAdvanceRequested()) {
                        advanceLine();
                        jv_speak_continue(engine,selectSpeakScore(),speakRate());
                    }
                    publishSpeakWord();
                }
            });
            float left=value[0],right=value[1];
#ifdef STIMMVERK_EXT_INPUT_TRACE
            pass.output[0]=std::max(pass.output[0],std::abs(left));pass.output[1]=std::max(pass.output[1],std::abs(right));
#endif
            if(left!=0) silentChannels&=~uint64(1);
            if(right!=0) silentChannels&=~uint64(2);
            if(data.symbolicSampleSize==kSample32) {
                data.outputs[0].channelBuffers32[0][sample]=left;
                data.outputs[0].channelBuffers32[1][sample]=right;
            } else {
                data.outputs[0].channelBuffers64[0][sample]=left;
                data.outputs[0].channelBuffers64[1][sample]=right;
            }
        }
        data.outputs[0].silenceFlags=silentChannels;
        return kResultOk;
    }
    IPlugView* PLUGIN_API createView(FIDString name) override {
 #if defined(STIMMVERK_USE_VSTGUI) && (defined(_WIN32) || defined(__APPLE__))
        if(name && std::strcmp(name,ViewType::kEditor)==0)return new EditorVstGui(*this);
#elif defined(_WIN32)
        if(name && std::strcmp(name,ViewType::kEditor)==0)return new View(*this);
#endif
        return nullptr;
    }
    bool edit(int row,std::string_view text,int lang=-1) {
        if(row<0||row>=lineCount)return false;
        std::lock_guard<std::mutex> lock(mutex);
        Line line;
        if(!makeLine(text,lang<0 ? bank.language:lang,line))return false;
        auto copy=std::make_unique<Bank>(bank);
        copy->lines[row]=line;
        return commitLyrics(*copy,phonemes);
    }
    int currentModel() const {return jv_vtrx_index(control(Vtrx));}
    std::array<bool,lineCount> phonemeRowFlags(int model) {
        std::lock_guard<std::mutex> lock(mutex);
        std::array<bool,lineCount> flags{};
        if(model>=0)for(int row=0;row<lineCount;++row)flags[row]=bool(phonemes[model][row]);
        return flags;
    }
    std::string displayedDocument(int model) {
        std::lock_guard<std::mutex> lock(mutex);
        return displayedDocumentLocked(model);
    }
    bool convertLine(int row,int model) {
        if(row<0 || row>=lineCount || model<0 || model>=JV_VTRX_COUNT)return false;
        std::lock_guard<std::mutex> lock(mutex);
        if(model!=currentModel())return false;
        auto models=phonemes;
        auto& override=models[model][row];
        if(override) {
            if(override->canRevertTo(bank.lines[row])) {
                override.reset();
                return commitLyrics(bank,models);
            }
            return true;
        }
        if(!bank.lines[row].original[0])return true;
        const double reader=control(Newspeak);
        std::string value;
        if(!transcribeLine(bank.lines[row],bank.language,model,
                           !automaticSpeech(reader),value))return false;
        if(value.empty())return true;
        auto converted=compilePhonemeLine(value,bank.language,model,bank.lines[row].original.data());
        if(!converted)return false;
        override=std::move(converted);
        return commitLyrics(bank,models);
    }
    bool setDocument(std::string_view text,int model=-1,int replacedRow=-1,std::string* error=nullptr) {
        if(error)error->clear();
        if(model<0)model=currentModel();
        std::lock_guard<std::mutex> lock(mutex);
        Bank copy=bank;
        auto rows=phonemes[model];
        size_t start=0;
        for(int row=0;row<lineCount;++row) {
            auto end=text.find('\n',start);
            auto part=text.substr(start,end==std::string_view::npos ? text.size()-start:end-start);
            if(!part.empty() && part.back()=='\r')part.remove_suffix(1);
            if(rows[row]) {
                if(part==bank.lines[row].original.data() && part!=rows[row]->display) {
                    rows[row].reset(); // native editor Undo restored the original source
                } else if(part!=rows[row]->display && !part.empty() &&
                          (rows[row]->display.empty() || row==replacedRow) &&
                          part.find_first_of("[]")==std::string_view::npos) {
                    // Typing a fresh lyric after clearing or replacing a whole phoneme row.
                    if(!makeLine(part,bank.language,copy.lines[row]))return false;
                    rows[row].reset();
                } else if(part!=rows[row]->display) {
                    UnknownPhoneme unknown;
                    auto updated=compilePhonemeLine(part,rows[row]->language,model,{},error ? &unknown : nullptr);
                    if(!updated) {
                        if(error && !unknown.token.empty()) {
                            const char* name=unknown.model==JV_VTRX_OFF ? "VOICE" : vtrxProfileNames[unknown.model];
                            *error="Unknown phoneme '"+unknown.token+"' for "+name+" on line "+std::to_string(row+1)+".";
                        }
                        return false;
                    }
                    rows[row]=std::move(updated);
                }
            } else if(part!=bank.lines[row].original.data() && !makeLine(part,bank.language,copy.lines[row]))return false;
            if(end!=std::string_view::npos && row==lineCount-1)return false;
            start=end==std::string_view::npos ? text.size():end+1;
        }
        auto models=phonemes;
        models[model]=std::move(rows);
        return commitLyrics(copy,models);
    }
    ParamValue PLUGIN_API getParamNormalized(ParamID id) override {
        if(id>=modParamBase && id<modParamBase+modParamCount)return modParams[id-modParamBase].load();
        if(int i=controlIndex(id);i>=0)return controls[i].load();
        if(id==oldAttackSv02ID)return oldAttackSv02.load();
        if(id==1)return selected.load()/double(lineCount-1);
        return SingleComponentEffect::getParamNormalized(id);
    }
    tresult PLUGIN_API setParamNormalized(ParamID id,ParamValue v) override {
        if(!std::isfinite(v))return kInvalidArgument;
        if(id==oldAttackSv02ID){v=v>=.5;oldAttackSv02.store(v!=0);}
        if(id>=modParamBase && id<modParamBase+modParamCount){modParams[id-modParamBase].store(std::clamp(v,0.0,1.0));++modRevision;}
        if(int i=controlIndex(id);i>=0){if(i==Vtrx)v=jv_vtrx_normalized(jv_vtrx_index(v)); if(i==Newspeak)v=textMode(v); if(i==ExtInput)v=std::round(std::clamp(v,0.0,1.0)*2)/2;double before=controls[i].exchange(std::clamp(v,0.0,1.0));
            if(i==Newspeak && before!=v){speakResetRequested.store(true);requestedLine.store(selected.load());}}
        return SingleComponentEffect::setParamNormalized(id,v);
    }
    void toggleOldAttackSv02() {
        const double value=!oldAttackSv02.load();
        beginEdit(oldAttackSv02ID);setParamNormalized(oldAttackSv02ID,value);performEdit(oldAttackSv02ID,value);endEdit(oldAttackSv02ID);
    }
    double control(int i) const {return controls[i].load();}
    double modControl(int i) const {return modParams[i].load();}
    using InitClock=std::chrono::steady_clock;
    void initPreset(bool forceRestore=false,InitClock::time_point now=InitClock::now()) {
        bool restore=initHasSnapshot && (forceRestore || (initArmed && now<initDeadline));
        if(forceRestore && !initHasSnapshot)return;
        std::array<double,controlCount> targetControls{};
        std::array<double,modParamCount> targetMods{};
        if(restore){targetControls=initControls;targetMods=initMods;initArmed=false;}
        else {
            for(int i=0;i<controlCount;++i)initControls[i]=controls[i].load();
            for(int i=0;i<modParamCount;++i)initMods[i]=modParams[i].load();
            initHasSnapshot=initArmed=true;initDeadline=now+std::chrono::seconds(2);
            initOldAttackSv02=oldAttackSv02.load();
            targetControls=controlDefaults;
            for(int i=0;i<modParamCount;++i)
                targetMods[i]=i<24 ? (i%3==2 ? .5:initMods[i]):modDefault(i);
        }
        auto apply=[&](ParamID id,double value){if(getParamNormalized(id)!=value){beginEdit(id);setParamNormalized(id,value);performEdit(id,value);endEdit(id);}};
        apply(oldAttackSv02ID,restore && initOldAttackSv02);
        for(int i=0;i<controlCount;++i)apply(controlID(i),targetControls[i]);
        for(int i=0;i<modParamCount;++i)apply(modParamBase+i,targetMods[i]);
    }
    double initLevel(InitClock::time_point now=InitClock::now()) const {
        if(!initArmed)return 0;
        return std::clamp(std::chrono::duration<double>(initDeadline-now).count()/2.0,0.0,1.0);
    }
    void modGestureBegin(int i){beginEdit(modParamBase+i);}
    void modGestureValue(int i,double value){setParamNormalized(modParamBase+i,std::clamp(value,0.0,1.0));performEdit(modParamBase+i,std::clamp(value,0.0,1.0));}
    void modGestureEnd(int i){endEdit(modParamBase+i);}
    void gestureBegin(int i){beginEdit(controlID(i));}
    void gestureValue(int i,double value) {
        value=std::clamp(value,0.0,1.0);
        if(i==Voices)value=std::round(value*63)/63;
        if(i==Legato || i==Unison || i==Unison2 || i==Unison3 || i==UnisonModels || i==Mono || i==Velo || i==Sub)value=value>=.5 ? 1:0;
        if(i==Newspeak)value=textMode(value);
        if(i==ExtInput)value=std::round(value*2)/2;
        if(i==Chords)value=std::round(value*2)/2;
        if(i==PitchBendRange)value=std::round(value*12)/12;
        if(i==GlideDirection)value=std::round(value*2)/2;
        setParamNormalized(controlID(i),value);performEdit(controlID(i),value);
    }
    void gestureEnd(int i){endEdit(controlID(i));}
    bool setLanguage(int lang) {
        if(lang<1||lang>9)return false;
        std::lock_guard<std::mutex> lock(mutex);Bank copy=bank;
        for(int i=0;i<lineCount;++i)if(!makeLine(bank.lines[i].original.data(),lang,copy.lines[i]))return false;
        copy.language=lang;
        if (!commitLyrics(copy,phonemes)) return false;
        activeLanguage.store(lang);++languageRevision;return true;
    }
    Bank snapshot() {std::lock_guard<std::mutex> lock(mutex);Bank copy=bank;copy.selected=selected.load();return copy;}
    void rememberClearedText(std::string text,InitClock::time_point now=InitClock::now()) {
        std::lock_guard<std::mutex> lock(mutex);clearedText=std::move(text);clearedCommittedText=displayedDocumentLocked(currentModel());
        clearedModel=currentModel();
        clearedRows=phonemes[clearedModel];
        for(int row=0;row<lineCount;++row)clearedSources[row]=bank.lines[row].original.data();
        hasClearedText=true;clearRestoreArmed=true;clearRestoreDeadline=now+std::chrono::seconds(2);
    }
    bool restoreClearedDocument(int model) {
        std::lock_guard<std::mutex> lock(mutex);
        if(!hasClearedText || clearedModel!=model || currentModel()!=model)return false;
        Bank restored=bank;
        for(int row=0;row<lineCount;++row)
            if(!makeLine(clearedSources[row],bank.language,restored.lines[row]))return false;
        auto models=phonemes;
        models[model]=clearedRows;
        return commitLyrics(restored,models);
    }
    bool getClearedText(std::string& text,std::string& committed) {
        std::lock_guard<std::mutex> lock(mutex);if(!hasClearedText || clearedModel!=currentModel())return false;
        clearRestoreArmed=false;text=clearedText;committed=clearedCommittedText;return true;
    }
    bool getRecentlyClearedText(std::string& text,std::string& committed,InitClock::time_point now=InitClock::now()) {
        std::lock_guard<std::mutex> lock(mutex);
        bool restore=hasClearedText && clearedModel==currentModel() && clearRestoreArmed && now<clearRestoreDeadline;clearRestoreArmed=false;
        if(!restore)return false;text=clearedText;committed=clearedCommittedText;return true;
    }
    void pick(int line) {
        if(line<0||line>=lineCount)return;
        {std::lock_guard<std::mutex> lock(mutex);bank.selected=line;++revision;}
        selected.store(line);
        requestedLine.store(line);
        beginEdit(1);setParamNormalized(1,line/double(lineCount-1));performEdit(1,line/double(lineCount-1));endEdit(1);
    }
    uint32_t version() const {return revision.load();}
    uint64_t currentWord() const {return highlightedWord.load();}
    int currentLine() const {return selected.load();}
    int currentLanguage() const {return activeLanguage.load();}
    bool lyricsLocked() const {return lyricsLock.load();}
    void setLyricsLocked(bool value) {lyricsLock.store(value);}
    tresult PLUGIN_API setComponentState(IBStream* state) override {return setState(state);}
    tresult PLUGIN_API getEditorState(IBStream* state) override {return getState(state);}
    tresult PLUGIN_API setEditorState(IBStream* state) override {setState(state);return kResultOk;}
    unsigned syllablePosition(){return jv_position(engine);}
    tresult PLUGIN_API getState(IBStream* stream) override {
        if(!stream)return kInvalidArgument;
        Bank copy;
        PhonemeModels saved;
        {std::lock_guard<std::mutex> lock(mutex);copy=bank;copy.selected=selected.load();saved=phonemes;}
        uint32_t count=0;
        for(const auto& rows:saved)for(const auto& row:rows)if(row)++count;
        const uint32_t magic=0x31565453;
        auto write=[&](const void* p,int n){int32 done=0;return stream->write(const_cast<void*>(p),n,&done)==kResultOk && done==n;};
        const auto& sc01Rows=saved[JV_VTRX_SV01];
        bool hasSc01=std::any_of(sc01Rows.begin(),sc01Rows.end(),[](const auto& row){return bool(row);});
        const uint32_t oldAttack=oldAttackSv02.load();
        const double mixed=controls[UnisonModels].load();
        const bool extended=oldAttack || mixed!=0;
        const uint32_t version=mixed!=0 ? stateVersion : oldAttack ? 30u : hasSc01 ? 29u : count ? 28u : 26u;
        uint32_t values[]={magic,version,uint32_t(copy.language),uint32_t(copy.selected)};
        if(!write(values,sizeof values))return kResultFalse;
        for(auto& l:copy.lines) {
            uint32_t len=uint32_t(std::strlen(l.original.data()));
            if(!write(&len,4)||!write(l.original.data(),int(len)))return kResultFalse;
        }
        for(int i=0;i<controlCount;++i){
            double v=i==UnisonModels ? mixed : controls[i].load();
            if(!write(&v,sizeof v))return kResultFalse;
        }
        for(auto& c:modParams){double v=c.load();if(!write(&v,sizeof v))return kResultFalse;}
        if(extended && !write(&oldAttack,sizeof oldAttack))return kResultFalse;
        if(count || extended) {
            if(!write(&count,sizeof count))return kResultFalse;
            for(unsigned model=0;model<saved.size();++model)for(unsigned row=0;row<lineCount;++row) {
                const auto& ph=saved[model][row];
                if(!ph)continue;
                uint32_t header[]={model,row,(uint32_t)ph->language,(uint32_t)ph->display.size(),ph->canRevertTo(copy.lines[row]) ? 1u : 0u};
                if(!write(header,sizeof header) || (header[3] && !write(ph->display.data(),int(header[3]))))return kResultFalse;
            }
        }
        return kResultOk;
    }
    tresult PLUGIN_API setState(IBStream* stream) override {
        if(!stream)return kInvalidArgument;
        Bank copy;
        auto read=[&](void* p,int n){int32 done=0;return stream->read(p,n,&done)==kResultOk && done==n;};
        uint32_t values[4]{};
        if(!read(values,sizeof values)||values[0]!=0x31565453||(values[1]<15 || values[1]>stateVersion)||values[2]<1||values[2]>9||values[3]>=lineCount)return kResultFalse;
        copy.language=int(values[2]);copy.selected=int(values[3]);
        for(auto& l:copy.lines) {
            uint32_t len=0;char text[textBytes]{};
            if(!read(&len,4)||len>=textBytes||!read(text,int(len))||!makeLine(std::string_view(text,len),copy.language,l))return kResultFalse;
        }
        auto restored=controlDefaults;
        for(int i=0;i<controlCount;++i){
            if((i==Tight && values[1]<22) || (i==Legato && values[1]<23) || (i==RetiredDictionary && values[1]<25) || (i>=Wire && values[1]<26))continue;
            auto& v=restored[i];if(!read(&v,sizeof v)||!std::isfinite(v)||v<0||v>1)return kResultFalse;
        }
        // Earlier states used this slot for a retired effect.
        if(values[1]<31)restored[UnisonModels]=0;
        std::array<double,modParamCount> modRestored{};
        for(int i=0;i<modParamCount;++i){
            if((i==transposeParam && values[1]<17) || (i==oscGainParam && values[1]<19)){modRestored[i]=modDefault(i);continue;}
            auto& v=modRestored[i];if(!read(&v,sizeof v)||!std::isfinite(v)||v<0||v>1)return kResultFalse;
        }
        if(values[1]==20) {
            double retiredSpeakModel;
            if(!read(&retiredSpeakModel,sizeof retiredSpeakModel))return kResultFalse;
        }
        if(values[1]==18 || values[1]==19) {
            uint32_t legacy=0;
            if(!read(&legacy,sizeof legacy) || legacy>1)return kResultFalse;
            if(restored[Newspeak]<.5)restored[Newspeak]=legacy ? 0:speakValue;
        }
        if(values[1]==15)restored[Vtrx]=0;
        if(values[1]<24) {
            restored[PitchBendRange]=std::round(restored[PitchBendRange]*11)/12;
            restored[Divide]=.5-.5*restored[Divide];
        }
        uint32_t oldAttack=0;
        if(values[1]>=30 && (!read(&oldAttack,sizeof oldAttack) || oldAttack>1))return kResultFalse;
        PhonemeModels loaded{};
        if(values[1]>=27) {
            uint32_t count=0;
            if(!read(&count,sizeof count) || count>lineCount*JV_VTRX_COUNT)return kResultFalse;
            for(unsigned i=0;i<count;++i) {
                uint32_t h[4]{};
                if(!read(h,sizeof h) || h[0]>=JV_VTRX_COUNT || h[1]>=lineCount ||
                   h[2]<1 || h[2]>9 || h[3]>phonemeTextLimit)return kResultFalse;
                std::string display(h[3],'\0');
                uint32_t generated=0;
                if(values[1]>=28 && (!read(&generated,sizeof generated) || generated>1))return kResultFalse;
                auto& slot=loaded[h[0]][h[1]];
                if(slot || (h[3] && !read(display.data(),int(h[3]))))return kResultFalse;
                bool legacySc01=h[0]==JV_VTRX_SV01 && values[1]<29;
                if(legacySc01)migrateSc01VowelNames(display);
                if(values[1]==27) {
                    // Older projects saved only the spelling. Enable return only on an exact match.
                    std::string inferred;
                    double reader=restored[Newspeak];
                    generated=!display.empty() && transcribeLine(copy.lines[h[1]],copy.language,int(h[0]),
                        !automaticSpeech(reader),inferred,true) && inferred==display;
                }
                slot=compilePhonemeLine(display,int(h[2]),int(h[0]),generated ? copy.lines[h[1]].original.data() : "");
                if(!slot)return kResultFalse;
            }
        }
        for(int i=0;i<controlCount;++i)if(!retiredControl(i))setParamNormalized(controlID(i),restored[i]);
        for(int i=0;i<modParamCount;++i)setParamNormalized(modParamBase+i,modRestored[i]);
        {std::lock_guard<std::mutex> lock(mutex);
            const bool locked=lyricsLock.load();
            if(locked){copy.language=bank.language;copy.lines=bank.lines;}
            if (!commitLyrics(copy,locked ? phonemes : loaded)) return kResultFalse;}
        setParamNormalized(oldAttackSv02ID,oldAttack);
        speakResetRequested.store(true);
        selected.store(copy.selected);
        requestedLine.store(copy.selected);
        setParamNormalized(1,copy.selected/double(lineCount-1));
        return kResultOk;
    }
private:
    struct SplitKey { int pitch=0, id=-1; uint32_t age=0; bool down=false; };
    struct SplitNote { int pitch=0, id=-1, voiceId=0, count=0; uint32_t age=0; std::array<uint8_t,64> notes{}; };
    std::array<SplitKey,128> splitKeys{};
    std::array<SplitNote,128> splitNotes{};
    bool splitSustain=false, splitMode=false;
    uint32_t splitAge=0;
    int splitVoiceId=0;
    struct LegatoOff {NoteOffEvent note; int index; bool used;};
    // Overlapping physical keys still get an off after their voice has moved.
    struct RetiredKey {int channel=-1,pitch=0,id=-1;};
    std::array<RetiredKey,128> retired{};
    bool consumeRetired(const NoteOffEvent& off){
        for(auto& key:retired)if(key.channel==off.channel && key.pitch==off.pitch &&
                                   (off.noteId<0 || key.id==off.noteId)){
            key.channel=-1;
            return true;
        }
        return false;
    }
    bool continueNote(const NoteOnEvent& n,int velocity,bool chord,LegatoOff* offs,int count){
        // Prefer the outgoing note nearest the incoming pitch for chord changes.
        int best=-1;
        for(int i=0;i<count;++i)if(!offs[i].used && offs[i].note.channel==n.channel &&
            (best<0 || std::abs(offs[i].note.pitch-n.pitch)<std::abs(offs[best].note.pitch-n.pitch)))best=i;
        bool overlap=best<0;
        if(overlap && (chord || (!splitMode && controls[Mono].load()<.5)))return false;
        RetiredKey* debt=nullptr;
        if(overlap){
            for(auto& key:retired)if(key.channel<0){debt=&key;break;}
            if(!debt)return false;
        }
        int pitch=overlap ? -1:offs[best].note.pitch;
        int id=overlap ? -1:offs[best].note.noteId;
        SplitNote* group=nullptr;
        if(splitMode){
            for(auto& g:splitNotes)if(g.age && (overlap || (g.pitch==pitch && (id<0 || id==g.id))) &&
                    (!group || (overlap ? g.age>group->age:g.age<group->age)))group=&g;
            if(!group)return false;
            id=group->voiceId;
        }
        if(!jv_legato_note(engine,n.channel,&pitch,&id,splitMode,n.pitch,n.noteId,velocity,chord))return false;
        if(debt)*debt={n.channel,group ? group->pitch:pitch,group ? group->id:id};
        if(group){group->pitch=n.pitch;group->id=n.noteId;group->age=++splitAge;}
        if(best>=0)offs[best].used=true;
        return true;
    }
    void clearSplit(){retired={};splitKeys={};splitNotes={};splitAge=0;splitVoiceId=0;splitSustain=false;}
    std::array<double,controlCount> appliedControls;
    void applyEngineControl(int i,double value,bool event=false) {
        if(i==ExtInput)value=value>=.75;
        else if(splitMode && i==Voices)value=1;
        else if(splitMode && i==Mono)value=0;
        if(value==appliedControls[i]) {
            if(i==Voices || i==Mono)jv_enforce_voice_policy(engine,i);
            // Replaying a basic control at its sample offset also replaces
            // that field on voices which have already run their matrix.
            if(!event || i>JV_CTRL_ARTIC)return;
        }
        appliedControls[i]=value;
        jv_control(engine,i,value);
    }
    void updateSplitMode(double inputMode) {
        bool next=inputMode>=.25 && inputMode<.75;
        if(next==splitMode)return;
        jv_panic(engine);
        clearSplit();
        splitMode=next;
        // A note later in this host block uses the new allocation policy.
        applyEngineControl(Voices,controls[Voices].load());
        applyEngineControl(Mono,controls[Mono].load());
    }
    void splitRefresh(bool usePhraseStartPitch=false) {
        std::array<uint8_t,64> notes{};int count=0;
        for(const auto& key:splitKeys)if(key.age && count<int(notes.size()))notes[count++]=uint8_t(key.pitch);
        int voices=1+(int)std::lround(controls[Voices].load()*63);
        if(speakMode()) {
            std::sort(notes.begin(),notes.begin()+count);
            count=int(std::unique(notes.begin(),notes.begin()+count)-notes.begin());
        }
        int layers=controls[Unison].load()>=.5 && count ? std::max(1,voices/count):1;
        if(controls[Unison].load()>=.5 && controls[Sub].load()>=.5 && layers<4 && count*(layers+1)<=64)++layers;
        if(speakMode()) {
            // A phrase can start from its CH1 pitch before CH2 is played.
            if(count || !usePhraseStartPitch)jv_speak_revoice(engine,notes.data(),count,layers);
            return;
        }
        for(auto& group:splitNotes)if(group.age){
            jv_split_revoice(engine,group.voiceId,notes.data(),count,layers);
            group.notes=notes;group.count=count;
        }
    }
    bool splitKeyOn(int pitch,int id,bool refresh=true) {
        for(auto& key:splitKeys)if(!key.age) {
            key={pitch,id,++splitAge,true};
            if(refresh)splitRefresh();
            return true;
        }
        return false;
    }
    bool splitKeyOff(int pitch,int id,bool refresh=true) {
        SplitKey* match=nullptr;SplitKey* fallback=nullptr;
        for(auto& key:splitKeys)if(key.age && key.down && key.pitch==pitch){
            if(!fallback || key.age<fallback->age)fallback=&key;
            if((id<0 || key.id==id) && (!match || key.age<match->age))match=&key;
        }
        if(!match)match=fallback;
        if(!match)return false;
        match->down=false;
        if(splitSustain)return false;
        match->age=0;
        if(refresh)splitRefresh();
        return true;
    }
    void splitNoteOn(int pitch,int id,int velocity) {
        SplitNote* group=nullptr;
        for(auto& note:splitNotes)if(!note.age){group=&note;break;}
        if(!group)return;
        *group={};group->pitch=pitch;group->id=id;group->age=++splitAge;
        if(splitVoiceId>=2000000000)splitVoiceId=0;
        group->voiceId=++splitVoiceId;
        int keyCount=0;for(const auto& key:splitKeys)if(key.age && keyCount<64)++keyCount;
        int voices=1+(int)std::lround(controls[Voices].load()*63);
        int layers=controls[Unison].load()>=.5 ? (keyCount ? std::max(1,voices/keyCount):voices):1;
        if(controls[Unison].load()>=.5 && controls[Sub].load()>=.5 && layers<4 && keyCount*(layers+1)<=64)++layers;
        for(const auto& key:splitKeys)if(key.age && group->count<int(group->notes.size())){
            jv_split_note_on(engine,key.pitch,velocity,group->count>0,group->voiceId,layers,controls[Mono].load()>=.5);
            group->notes[group->count++]=uint8_t(key.pitch);
        }
        if(!group->count){
            jv_split_note_on(engine,60,velocity,0,group->voiceId,layers,controls[Mono].load()>=.5);
            jv_split_revoice(engine,group->voiceId,group->notes.data(),0,layers);
        }
    }
    void splitNoteOff(int pitch,int id) {
        SplitNote* group=nullptr;SplitNote* fallback=nullptr;
        for(auto& note:splitNotes)if(note.age && note.pitch==pitch){
            if(!fallback || note.age<fallback->age)fallback=&note;
            if((id<0 || note.id==id) && (!group || note.age<group->age))group=&note;
        }
        if(!group)group=fallback;
        if(!group)return;
        jv_split_release(engine,group->voiceId);
        group->age=0;
    }
    void syncModulation(){uint32_t revision=modRevision.load();if(revision==modApplied)return;double values[modParamCount];for(int i=0;i<modParamCount;++i)values[i]=modParams[i].load();auto config=makeModConfig(values);jv_mod_configure(engine,&config);modApplied=revision;}
    bool speakMode() const {return automaticSpeech(controls[Newspeak].load());}
    double speakRate() const {return plainControl(SpeechRate,controls[SpeechRate].load())/100.;}
    const jv_speak_score* selectSpeakScore() {
        int line=resolveJump(rt.selected);
        if(isBlankLine(line))line=resolveJump(0);
        if(line!=rt.selected)selectLine(line);
        speakLine=rt.selected;
        speakModel=appliedModel;
        speakRevision=appliedRevision;
        return activeScores ? (*activeScores)[speakModel][speakLine].get() : nullptr;
    }
    void publishSpeakWord() {
        unsigned first=0,last=0,language=0;
        const int state=jv_speak_span(engine,&first,&last,&language);
        uint64_t word=0;
        if(state>0 && speakModel==appliedModel && speakLine==rt.selected && speakRevision==appliedRevision && first<last && last<textBytes) {
            const auto& line=rt.lines[speakLine];
            unsigned a=line.sourceStart[first],b=line.sourceEnd[last-1];
            if(a<b)word=packWord(speakRevision,speakLine,a,b);
            if(language>=1 && language<=9)activeLanguage.store(language);
        }
        highlightedWord.store(word);
    }
    void publishWord(){
        int lang=jv_current_language(engine);if(lang>=1 && lang<=9)activeLanguage.store(lang);
        unsigned first=0,last=0;const Line& line=rt.lines[rt.selected];
        if(!jv_word_span(engine,&first,&last) || first>=last || last>=textBytes || !line.sung[first] || !line.sung[last-1]){highlightedWord.store(0);return;}
        unsigned a=line.sourceStart[first],b=line.sourceEnd[last-1];
        if(a>=b){highlightedWord.store(0);return;}
        highlightedWord.store(packWord(appliedRevision,rt.selected,a,b));
    }
    void applyParameter(ParamID id,double v) {
        if(!std::isfinite(v))return;v=std::clamp(v,0.0,1.0);
        if(id==oldAttackSv02ID){
            oldAttackSv02.store(v>=.5);
            jv_set_old_attack_sv02(engine,v>=.5);
        }else if(id==1)selectLine(int(v*(lineCount-1)+.5));
        else if(int i=controlIndex(id);i>=0){if(i==Vtrx)v=jv_vtrx_normalized(jv_vtrx_index(v)); if(i==Newspeak)v=textMode(v); if(i==ExtInput)v=std::round(std::clamp(v,0.0,1.0)*2)/2;double before=controls[i].exchange(v);
            if(i==Vtrx)syncBank();
            if(i==ExtInput)updateSplitMode(v);
            applyEngineControl(i,v,true);
            if(i==Newspeak && before!=v) {
                jv_speak_stop(engine);
                selectLine(selected.load());
            }}
        else if(id>=4000 && id<4016)jv_bend(engine,int(id-4000),2*v-1);
        else if(id>=4100 && id<4116)jv_mod_wheel(engine,int(id-4100),v);
        else if(id>=4200 && id<4216){
            int channel=int(id-4200);
            if(splitMode && channel==1){
                splitSustain=v>=.5;
                if(!splitSustain){
                    bool released=false;
                    for(auto& key:splitKeys)if(key.age && !key.down){key.age=0;released=true;}
                    if(released || !speakMode())splitRefresh();
                }
            } else jv_sustain(engine,channel,v);
        }
        else if(id>=4300 && id<4316)jv_mod_expression(engine,int(id-4300),v);
        else if(id>=4400 && id<4416)jv_mod_aftertouch(engine,int(id-4400),v);
        else if(id>=modParamBase && id<modParamBase+modParamCount){modParams[id-modParamBase].store(v);++modRevision;syncModulation();}
        else if(id>=100){jv_panic(engine);held.fill(0);clearSplit();}
    }
    void syncBank() {
        int model=currentModel();
        uint32_t v=revision.load();if(v==appliedRevision && appliedModel==model)return;
        std::unique_lock<std::mutex> lock(mutex,std::try_to_lock);if(!lock)return;
        int old=rt.selected;
        bool languageChanged=rt.language!=bank.language || appliedLanguageRevision!=languageRevision.load();
        const auto& rows=phonemes[model];
        const Line& after=rows[old] ? rows[old]->playback : bank.lines[old];
        bool sameText=!rows[old] && rt.lines[old].original==after.original && appliedModel==model;
        bool changed=languageChanged || rt.lines[old].sung!=after.sung || rt.lines[old].languages!=after.languages || rt.lines[old].speeds!=after.speeds;
        if(!speakMode() && languageChanged && sameText){
            const Line &before=rt.lines[old];unsigned short positions[textBytes]{};
            size_t a=std::strlen(before.sung.data()),b=std::strlen(after.sung.data()),j=0;
            for(size_t i=0;i<a;++i){unsigned target=before.sourceStart[i];while(j<b && after.sourceEnd[j]<=target)++j;positions[i]=(unsigned short)j;}
            for(size_t i=a;i<textBytes;++i)positions[i]=(unsigned short)b;
            jv_retarget_languages(engine,before.sung.data(),after.sung.data(),bank.language,after.languages.data(),after.speeds.data(),positions);
        }
        activeScores=scores.get();
        rt=bank;
        for(int i=0;i<lineCount;++i)if(rows[i])rt.lines[i]=rows[i]->playback;
        appliedModel=model;rt.selected=old;appliedLanguageRevision=languageRevision.load();appliedRevision=revision.load();
        if(changed && !(languageChanged && sameText))selectLine(old);
    }
    // -1: no marker, -2: next line, 0..11: explicit destination.
    static bool emptyLyrics(std::string_view text) {
        jv_lyric_route route{};
        for(unsigned pos=0;pos<text.size();) {
            if(text[pos]==' ' || text[pos]=='\t'){++pos;continue;}
            unsigned tag=jv_read_route_tag(text.data(),pos,unsigned(text.size()),&route);
            if(!tag)return false;
            pos+=tag;
        }
        return true;
    }
    bool isBlankLine(int line) const {return emptyLyrics(rt.lines[line].original.data());}
    int lineJump(int line,bool* only=nullptr) const {
        return jumpTarget(rt.lines[line].original.data(),only);
    }
    static int jumpTarget(std::string_view text,bool* only=nullptr) {
        while(!text.empty() && (text.back()==' ' || text.back()=='\t'))text.remove_suffix(1);
        size_t equal=text.rfind('=');if(equal==std::string_view::npos)return -1;
        auto suffix=text.substr(equal+1);int target=-2;
        if(!suffix.empty()){
            if(suffix.size()>2)return -1;int number=0;
            for(char c:suffix){if(c<'0' || c>'9')return -1;number=number*10+c-'0';}
            if(number<1 || number>lineCount)return -1;target=number-1;
        }
        if(target>=0 && equal && text[equal-1]=='\\')--equal;
        bool alone=emptyLyrics(text.substr(0,equal));
        if(only)*only=alone;
        return alone && target==-2 ? 0:target;
    }
    bool autoAdvanceRequested() const {return lineJump(rt.selected)!=-1;}
    bool isJumpOnlyLine(int line) const {bool only=false;return lineJump(line,&only)!=-1 && only;}
    int resolveJump(int line) const {
        unsigned visited=0;
        while(isJumpOnlyLine(line) && !(visited & (1u<<line))){visited|=1u<<line;line=lineJump(line);}
        return line;
    }
    void advanceLine(){int last=lineCount-1;while(last>0 && !rt.lines[last].original[0])--last;
        int next=lineJump(rt.selected);if(next<0)next=rt.selected>=last ? 0:rt.selected+1;
        selectLine(resolveJump(next));}
    void selectLine(int line) {
        highlightedWord.store(0);
        rt.selected=std::clamp(line,0,lineCount-1);selected.store(rt.selected);
        activeLanguage.store(rt.language);
        if (speakMode()) return;
        jv_text_languages(engine,rt.lines[rt.selected].sung.data(),rt.language,rt.lines[rt.selected].languages.data(),rt.lines[rt.selected].speeds.data());
    }
    TransportTracker transport;
    jv_engine* engine;
    Bank bank{},rt{};
    PhonemeModels phonemes{};
    using Score = std::shared_ptr<const jv_speak_score>;
    using Scores = std::array<std::array<Score,lineCount>,JV_VTRX_COUNT>;
    std::unique_ptr<Scores> scores, retainedScores;
    const Scores* activeScores=nullptr;

    inline static std::mutex instancesMutex;
    inline static std::vector<Plugin*> instances;
    static int voiceDataMask() {
        return jv_voice_available(JV_VTRX_SV01) | (jv_voice_available(JV_VTRX_SV02)<<1);
    }
    int scoreDataMask=-1;
    // Writers hold mutex. syncBank pins the matching generation without freeing
    // anything on the audio thread. Once triggered, the engine owns its events.
    bool commitLyrics(const Bank& nextBank,const PhonemeModels& models) {
        const int dataMask=voiceDataMask();
        auto next=std::make_unique<Scores>();
        for(int model=0;model<JV_VTRX_COUNT;++model) {
            for(int row=0;row<lineCount;++row) {
                const auto& ph=models[model][row];
                const auto& line=ph ? ph->playback : nextBank.lines[row];
                if (!line.sung[0]) continue;
                const auto& old=bank.lines[row];
                if (scores && dataMask==scoreDataMask && nextBank.language==bank.language && ph==phonemes[model][row] &&
                    (ph || (old.original==line.original && old.languages==line.languages))) {
                    (*next)[model][row]=(*scores)[model][row];
                    continue;
                }
                auto text=line.sung;
                if (jumpTarget(line.original.data())!=-1)
                    if (auto* jump=std::strrchr(text.data(),'=')) {
                        if (jump>text.data() && jump[-1]=='\\')--jump;
                        *jump=0;
                    }
                auto* score=jv_speak_prepare(text.data(),nextBank.language,line.languages.data(),
                                             line.speeds.data(),model);
                if (!score) return false;
                (*next)[model][row]=Score(score,jv_speak_free);
            }
        }
        if (activeScores==scores.get()) retainedScores=std::move(scores);
        scoreDataMask=dataMask;
        scores=std::move(next);
        bank=nextBank;
        phonemes=models;
        ++revision;
        return true;
    }
    int appliedModel=-1;
    std::string displayedDocumentLocked(int model) const {
        std::string result;
        for(int i=0;i<lineCount;++i) {
            if(i)result+='\n';
            const auto& ph=phonemes[model][i];
            result+=ph ? ph->display : bank.lines[i].original.data();
        }
        while(!result.empty() && result.back()=='\n')result.pop_back();
        return result;
    }
    std::mutex mutex;
    std::string clearedText,clearedCommittedText;
    std::array<std::string,lineCount> clearedSources;
    PhonemeRows clearedRows;
    int clearedModel=-1;
    bool hasClearedText=false;
    bool clearRestoreArmed=false;
    InitClock::time_point clearRestoreDeadline{};
    std::atomic<uint32_t> revision{1},languageRevision{0};uint32_t appliedRevision=0,appliedLanguageRevision=0;
    std::atomic<int> selected{0};
    std::atomic<int> activeLanguage{5};
    std::atomic<bool> oldAttackSv02{false};
    bool initOldAttackSv02=false;
    std::atomic<bool> lyricsLock{false};
    std::atomic<bool> speakResetRequested{false};
    int speakLine=0,speakModel=-1;
    uint32_t speakRevision=0;
    std::atomic<int> requestedLine{-1};
    std::atomic<uint64_t> highlightedWord{0};
    std::array<uint8_t,16> held{};
    std::array<std::atomic<double>,controlCount> controls;
    std::array<std::atomic<double>,modParamCount> modParams;
    std::atomic<uint32_t> modRevision{1};uint32_t modApplied=0;
    std::array<double,controlCount> initControls{};
    std::array<double,modParamCount> initMods{};
    InitClock::time_point initDeadline{};
    bool initArmed=false,initHasSnapshot=false;
    int sidechainActive=-1; // unknown until the host explicitly activates or disconnects input 0
#ifdef STIMMVERK_EXT_INPUT_TRACE
    ExtInputTrace trace;
#endif
    FixedRateStream stream;
};

 #if defined(STIMMVERK_USE_VSTGUI) && (defined(_WIN32) || defined(__APPLE__))
#include "EditorVstGui.inc"
#endif

#if defined(_WIN32) && !defined(STIMMVERK_USE_VSTGUI)
static int attachedViews=0;
static const wchar_t* editorClass=L"StimmverkEditorV2";
static const wchar_t* knobClass=L"StimmverkKnobV2";
static std::wstring wide(const char* text) {
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text,-1,nullptr,0);if(n<1)return {};
    std::wstring out(size_t(n),L'\0');MultiByteToWideChar(CP_UTF8,0,text,-1,out.data(),n);out.pop_back();return out;
}
static std::wstring lineLabel(int row) {
    static const wchar_t* notes[]={L"C",L"C#",L"D",L"D#",L"E",L"F",L"F#",L"G",L"G#",L"A",L"A#",L"B"};
    return std::to_wstring(row+1)+L"  /  "+notes[row%12]+(row==12 ? L"-1":L"-2");
}
View::View(Plugin& p):owner(p){rect={0,0,900,720};lastDrawn.fill(-1);owner.addRef();}
View::~View(){removed();owner.release();}
LRESULT CALLBACK View::proc(HWND h,UINT msg,WPARAM w,LPARAM l) {
    auto* self=reinterpret_cast<View*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if(msg==WM_NCCREATE){self=static_cast<View*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
    if(self && msg==WM_COMMAND){self->command(LOWORD(w),HIWORD(w));return 0;}
    if(self && msg==WM_TIMER){self->refresh();return 0;}
    return DefWindowProcW(h,msg,w,l);
}
LRESULT CALLBACK View::knobProc(HWND h,UINT msg,WPARAM w,LPARAM l) {
    auto* self=reinterpret_cast<View*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if(msg==WM_NCCREATE){self=static_cast<View*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
    if(!self)return DefWindowProcW(h,msg,w,l);
    int i=GetDlgCtrlID(h)-2000;
    if(i<0||i>=controlCount)return DefWindowProcW(h,msg,w,l);
    if(!IsWindowEnabled(h) && (msg==WM_LBUTTONDOWN || msg==WM_LBUTTONDBLCLK || msg==WM_MOUSEWHEEL || msg==WM_KEYDOWN))return 0;
    switch(msg) {
    case WM_PAINT:self->paintKnob(h,i);return 0;
    case WM_ERASEBKGND:return 1;
    case WM_SETFOCUS:case WM_KILLFOCUS:case WM_ENABLE:InvalidateRect(h,nullptr,FALSE);return 0;
    case WM_LBUTTONDOWN:
        SetFocus(h);SetCapture(h);self->dragging=i;self->dragY=GET_Y_LPARAM(l);self->dragStart=self->owner.control(i);self->owner.gestureBegin(i);return 0;
    case WM_MOUSEMOVE:
        if(self->dragging==i && GetCapture()==h){self->owner.gestureValue(i,adjustKnob(i,self->dragStart,(self->dragY-GET_Y_LPARAM(l))/160.0));InvalidateRect(h,nullptr,FALSE);}return 0;
    case WM_LBUTTONUP:
        if(self->dragging==i){self->owner.gestureEnd(i);self->dragging=-1;ReleaseCapture();}return 0;
    case WM_CAPTURECHANGED:
        if(self->dragging==i){self->owner.gestureEnd(i);self->dragging=-1;}return 0;
    case WM_LBUTTONDBLCLK:
        self->owner.gestureBegin(i);self->owner.gestureValue(i,controlDefaults[i]);self->owner.gestureEnd(i);InvalidateRect(h,nullptr,FALSE);return 0;
    case WM_MOUSEWHEEL:
    case WM_KEYDOWN: {
        double delta=msg==WM_MOUSEWHEEL ? GET_WHEEL_DELTA_WPARAM(w)/120.0 : w==VK_UP || w==VK_RIGHT ? 1 : w==VK_DOWN || w==VK_LEFT ? -1 : 0;
        if(!delta)return DefWindowProcW(h,msg,w,l);
        self->owner.gestureBegin(i);self->owner.gestureValue(i,adjustKnob(i,self->owner.control(i),delta*(i==Voices ? 1.0/63:.01)));self->owner.gestureEnd(i);InvalidateRect(h,nullptr,FALSE);return 0;
    }
    }
    return DefWindowProcW(h,msg,w,l);
}
void View::paintKnob(HWND h,int i) {
    PAINTSTRUCT ps{};HDC dc=BeginPaint(h,&ps);RECT r{};GetClientRect(h,&r);
    HDC screen=dc;HBITMAP bitmap=CreateCompatibleBitmap(screen,r.right,r.bottom);dc=CreateCompatibleDC(screen);auto oldBitmap=SelectObject(dc,bitmap);FillRect(dc,&r,GetSysColorBrush(COLOR_BTNFACE));
    bool enabled=IsWindowEnabled(h)!=FALSE;
    auto oldFont=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,enabled ? RGB(35,45,55):GetSysColor(COLOR_GRAYTEXT));
    RECT label{0,0,r.right,24};auto title=wide(i==MasterVolume ? "Master Vol":i==ModDecouple ? "Mod Dec.":controlNames[i]);DrawTextW(dc,title.c_str(),-1,&label,DT_CENTER|DT_SINGLELINE);
    int cx=r.right/2,cy=52;auto pen=CreatePen(PS_SOLID,2,enabled ? RGB(75,105,125):GetSysColor(COLOR_GRAYTEXT));auto brush=CreateSolidBrush(enabled ? RGB(245,247,250):GetSysColor(COLOR_BTNFACE));
    auto oldPen=SelectObject(dc,pen),oldBrush=SelectObject(dc,brush);Ellipse(dc,cx-25,cy-25,cx+25,cy+25);
    double n=owner.control(i),angle=(135+knobPosition(i,n)*270)*3.141592653589793/180;
    MoveToEx(dc,cx,cy,nullptr);LineTo(dc,cx+int(std::cos(angle)*20),cy+int(std::sin(angle)*20));
    SelectObject(dc,oldPen);SelectObject(dc,oldBrush);DeleteObject(pen);DeleteObject(brush);
    wchar_t value[64]{};double p=displayPlainControl(i,n);
    if(i==Shift)swprintf(value,64,L"%+.0f st",p);
    else if(i==SpeechRate)swprintf(value,64,L"%+.0f %%",p);
    else if(i==Voices)swprintf(value,64,L"%.0f",p);
    else if(i==Detune || i==ModDepth)swprintf(value,64,L"%.1f ct",p);
    else if(i==ModRate)swprintf(value,64,L"%.1f Hz",p);
    else if(i==Glide)swprintf(value,64,L"%.2f s",p);
    else if(i==Release)swprintf(value,64,L"%.0f ms",p);
    else if(i==MasterVolume)swprintf(value,64,L"%+.1f dB",p);
    else if(i==Smear)swprintf(value,64,L"%+.0f %%",p);
    else swprintf(value,64,L"%.0f %%",p);
    RECT number{0,83,r.right,108};DrawTextW(dc,value,-1,&number,DT_CENTER|DT_SINGLELINE);
    if(GetFocus()==h){RECT focus{2,1,r.right-2,r.bottom-2};DrawFocusRect(dc,&focus);}
    SelectObject(dc,oldFont);BitBlt(screen,0,0,r.right,r.bottom,dc,0,0,SRCCOPY);SelectObject(dc,oldBitmap);DeleteObject(bitmap);DeleteDC(dc);EndPaint(h,&ps);
}
tresult PLUGIN_API View::attached(void* parent,FIDString type) {
    if(!parent||window||isPlatformTypeSupported(type)!=kResultTrue)return kResultFalse;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCWSTR>(&View::proc),&module);
    WNDCLASSW wc{};wc.lpfnWndProc=proc;wc.hInstance=module;wc.lpszClassName=editorClass;
    wc.hCursor=LoadCursor(nullptr,IDC_ARROW);wc.hbrBackground=GetSysColorBrush(COLOR_BTNFACE);RegisterClassW(&wc);
    wc.lpfnWndProc=knobProc;wc.lpszClassName=knobClass;wc.style=CS_DBLCLKS;RegisterClassW(&wc);
    window=CreateWindowExW(0,editorClass,L"Stimmverk - work in progress",WS_CHILD|WS_VISIBLE|WS_CLIPCHILDREN,0,0,900,720,static_cast<HWND>(parent),nullptr,module,this);
    if(!window)return kResultFalse;++attachedViews;
    font=CreateFontW(-16,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
    auto control=[&](const wchar_t* cls,const wchar_t* title,DWORD style,int x,int y,int width,int height,int id){
        HWND h=CreateWindowExW(std::wcscmp(cls,L"EDIT")==0 ? WS_EX_CLIENTEDGE:0,cls,title,WS_CHILD|WS_VISIBLE|style,
            x,y,width,height,window,reinterpret_cast<HMENU>(INT_PTR(id)),module,nullptr);
        SendMessageW(h,WM_SETFONT,reinterpret_cast<WPARAM>(font),TRUE);return h;
    };
    control(L"STATIC",L"Stimmverk - work in progress",0,24,16,340,26,0);
    newspeak=control(L"BUTTON",L"SPEAK",BS_3STATE|WS_TABSTOP,384,12,138,28,30);
    external=control(L"BUTTON",L"Ext. input",BS_AUTOCHECKBOX|WS_TABSTOP,540,12,115,28,28);
    control(L"STATIC",L"Pitch bend",0,666,17,90,24,0);
    bendRange=control(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP,765,11,112,310,27);
    for(int i=1;i<=13;++i){int st=i==13 ? 24:i;auto label=L"+/- "+std::to_wstring(st)+L" st";SendMessageW(bendRange,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));}
    control(L"STATIC",L"Language",0,24,58,80,24,0);
    language=control(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP,105,53,85,280,20);
    for(int id:menuLanguages)SendMessageW(language,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(wide(languageNames[id-1]).c_str()));
    control(L"STATIC",L"Line",0,220,58,64,24,0);
    linePick=control(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP,285,53,105,420,21);
    for(int i=0;i<lineCount;++i)SendMessageW(linePick,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(lineLabel(i).c_str()));
    control(L"BUTTON",L"Previous",WS_TABSTOP,398,52,70,29,23);
    control(L"BUTTON",L"Next",WS_TABSTOP,472,52,70,29,24);
    control(L"BUTTON",L"Restart",WS_TABSTOP,546,52,72,29,22);
    unison=control(L"BUTTON",L"Unison",BS_AUTOCHECKBOX|WS_TABSTOP,625,53,73,28,25);
    sub=control(L"BUTTON",L"Sub",BS_AUTOCHECKBOX|WS_TABSTOP,791,53,50,28,33);
    mono=control(L"BUTTON",L"Mono",BS_AUTOCHECKBOX|WS_TABSTOP,842,53,55,28,29);
    legato=control(L"BUTTON",L"Legato",BS_AUTOCHECKBOX|WS_TABSTOP,791,89,85,28,34);
    control(L"STATIC",L"C-2 to B-2 (MIDI 0-11): select lines 1-12. C-1: next phoneme.",0,24,94,445,24,0);
    const int firstRow[]={SpeechRate,Shift,Smear,Resonance,Breath,Buzz,Grain,Artic,Release,PhonemeGlide};
    const int secondRow[]={Image,Detune,Voices,Swarm,ModDepth,ModRate,ModDecouple,Glide,Bloom,MasterVolume};
    for(int row=0;row<2;++row){int n=10;const int* indices=row ? secondRow:firstRow;
        for(int col=0;col<n;++col){int i=indices[col];knobs[i]=CreateWindowExW(0,knobClass,L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP,
            24+col*85,row ? 242:126,81,110,window,reinterpret_cast<HMENU>(INT_PTR(2000+i)),module,this);}}
    control(L"STATIC",L"Lyrics - one line per keyswitch. Up to 12 lines, 512 characters per line.",0,24,367,852,24,0);
    text=control(L"EDIT",L"",ES_MULTILINE|ES_WANTRETURN|ES_AUTOHSCROLL|ES_AUTOVSCROLL|ES_NOHIDESEL|WS_HSCROLL|WS_VSCROLL|WS_TABSTOP,24,395,852,200,1000);
    SendMessageW(text,EM_SETLIMITTEXT,lineCount*(2*maxCharacters+2),0);
    control(L"BUTTON",L"Select cursor line",WS_TABSTOP,24,632,275,32,26);
    control(L"STATIC",L"Glide direction",0,320,638,120,24,0);
    glideDirection=control(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP,450,632,130,160,31);
    for(auto* label:{L"Both",L"Up",L"Down"})SendMessageW(glideDirection,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(label));
    velo=control(L"BUTTON",L"Velo",BS_AUTOCHECKBOX|WS_TABSTOP,610,632,90,28,32);
    knobs[Squash]=CreateWindowExW(0,knobClass,L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP,750,600,110,110,window,reinterpret_cast<HMENU>(INT_PTR(2000+Squash)),module,this);
    status=control(L"STATIC",L"",0,24,685,690,26,0);
    seenRevision=0;refresh();SetTimer(window,1,80,nullptr);return CPluginView::attached(parent,type);
}
tresult PLUGIN_API View::removed() {
    if(dragging>=0){owner.gestureEnd(dragging);dragging=-1;}
    if(window){KillTimer(window,1);DestroyWindow(window);window=nullptr;if(--attachedViews==0){UnregisterClassW(editorClass,module);UnregisterClassW(knobClass,module);}}
    if(font){DeleteObject(font);font=nullptr;}return CPluginView::removed();
}
void View::refresh() {
    if(!window)return;uint32_t version=owner.version();
    if(version!=seenRevision){
        loading=true;auto bank=owner.snapshot();auto joined=document(bank);std::string crlf;
        for(char c:joined){if(c=='\n')crlf+='\r';crlf+=c;}
        auto value=wide(crlf.c_str());int len=GetWindowTextLengthW(text);std::wstring current(size_t(len)+1,L'\0');GetWindowTextW(text,current.data(),len+1);current.resize(size_t(len));
        if(value!=current){DWORD first=0,last=0;SendMessageW(text,EM_GETSEL,reinterpret_cast<WPARAM>(&first),reinterpret_cast<LPARAM>(&last));SetWindowTextW(text,value.c_str());SendMessageW(text,EM_SETSEL,first,last);}
        SendMessageW(language,CB_SETCURSEL,menuLanguageIndex(bank.language),0);seenRevision=version;loading=false;
    }
    if(!SendMessageW(linePick,CB_GETDROPPEDSTATE,0,0) && SendMessageW(linePick,CB_GETCURSEL,0,0)!=owner.currentLine())SendMessageW(linePick,CB_SETCURSEL,owner.currentLine(),0);
    if(GetFocus()==text)seenWord=~uint64_t{0};
    else {
        uint64_t word=owner.currentWord();
        if(uint32_t(word>>32)!=owner.version())word=0;
        if(word!=seenWord){
            if(word){int row=int((word>>20)&15)-1;LRESULT base=SendMessageW(text,EM_LINEINDEX,row,0);
                if(base>=0)SendMessageW(text,EM_SETSEL,WPARAM(base+wordFirst(word)),LPARAM(base+wordLast(word)));}
            else if(seenWord && seenWord!=~uint64_t{0})SendMessageW(text,EM_SETSEL,WPARAM(-1),0);
            seenWord=word;
        }
    }
    auto check=[&](HWND h,int i){auto state=owner.control(i)>=.5 ? BST_CHECKED:BST_UNCHECKED;if(SendMessageW(h,BM_GETCHECK,0,0)!=state)SendMessageW(h,BM_SETCHECK,state,0);};
    check(unison,Unison);check(mono,Mono);check(legato,Legato);
    const auto reader=owner.control(Newspeak);
    SendMessageW(newspeak,BM_SETCHECK,reader==speakValue ? BST_INDETERMINATE : reader==0 ? BST_UNCHECKED : BST_CHECKED,0);
    SetWindowTextW(newspeak,reader==newspeakValue ? L"NEWSPEAK" : reader==robotValue ? L"SPEAK Robot" : reader==speakValue ? L"SPEAK Human" : L"SPEAK");check(external,ExtInput);check(velo,Velo);check(sub,Sub);
    if(bool(IsWindowEnabled(sub))!=(owner.control(Unison)>=.5))EnableWindow(sub,owner.control(Unison)>=.5);
    if(knobs[Swarm] && bool(IsWindowEnabled(knobs[Swarm]))!=(owner.control(Unison)>=.5))EnableWindow(knobs[Swarm],owner.control(Unison)>=.5);
    int range=int(std::round(owner.control(PitchBendRange)*12));if(!SendMessageW(bendRange,CB_GETDROPPEDSTATE,0,0) && SendMessageW(bendRange,CB_GETCURSEL,0,0)!=range)SendMessageW(bendRange,CB_SETCURSEL,range,0);
    int direction=int(std::round(owner.control(GlideDirection)*2));
    if(!SendMessageW(glideDirection,CB_GETDROPPEDSTATE,0,0) && SendMessageW(glideDirection,CB_GETCURSEL,0,0)!=direction)SendMessageW(glideDirection,CB_SETCURSEL,direction,0);
    for(int i=0;i<controlCount;++i)if(knobs[i]){double value=owner.control(i);if(value!=lastDrawn[i]){lastDrawn[i]=value;InvalidateRect(knobs[i],nullptr,FALSE);}}

}
void View::command(int id,int notification) {
    if(loading)return;
    if(id==20 && notification==CBN_SELCHANGE){int index=int(SendMessageW(language,CB_GETCURSEL,0,0));if(index>=0 && index<int(std::size(menuLanguages)))owner.setLanguage(menuLanguages[index]);SetWindowTextW(status,L"Language changed. Original text preserved.");}
    else if(id==21 && notification==CBN_SELCHANGE)owner.pick(int(SendMessageW(linePick,CB_GETCURSEL,0,0)));
    else if(id==22)owner.pick(owner.currentLine());
    else if(id==23)owner.pick((owner.currentLine()+lineCount-1)%lineCount);
    else if(id==24)owner.pick((owner.currentLine()+1)%lineCount);
    else if(id==34){owner.gestureBegin(Legato);owner.gestureValue(Legato,SendMessageW(legato,BM_GETCHECK,0,0)==BST_CHECKED ? 1:0);owner.gestureEnd(Legato);}
    else if(id==25 || id==28 || id==29){int i=id==25 ? Unison:id==29 ? Mono:ExtInput;HWND h=id==25 ? unison:id==29 ? mono:external;owner.gestureBegin(i);owner.gestureValue(i,SendMessageW(h,BM_GETCHECK,0,0)==BST_CHECKED ? 1:0);owner.gestureEnd(i);}
    else if(id==33){owner.gestureBegin(Sub);owner.gestureValue(Sub,SendMessageW(sub,BM_GETCHECK,0,0)==BST_CHECKED ? 1:0);owner.gestureEnd(Sub);}
    else if(id==32){owner.gestureBegin(Velo);owner.gestureValue(Velo,SendMessageW(velo,BM_GETCHECK,0,0)==BST_CHECKED ? 1:0);owner.gestureEnd(Velo);}
    else if(id==30){owner.gestureBegin(Newspeak);owner.gestureValue(Newspeak,nextTextMode(owner.control(Newspeak)));owner.gestureEnd(Newspeak);}
    else if(id==27 && notification==CBN_SELCHANGE){owner.gestureBegin(PitchBendRange);owner.gestureValue(PitchBendRange,SendMessageW(bendRange,CB_GETCURSEL,0,0)/12.0);owner.gestureEnd(PitchBendRange);}
    else if(id==31 && notification==CBN_SELCHANGE){owner.gestureBegin(GlideDirection);owner.gestureValue(GlideDirection,SendMessageW(glideDirection,CB_GETCURSEL,0,0)/2.0);owner.gestureEnd(GlideDirection);}
    else if(id==26){int row=int(SendMessageW(text,EM_LINEFROMCHAR,WPARAM(-1),0));if(row>=0 && row<lineCount)owner.pick(row);}
    else if(id==1000 && notification==EN_CHANGE){
        int len=GetWindowTextLengthW(text);std::wstring input(size_t(len)+1,L'\0');GetWindowTextW(text,input.data(),len+1);
        int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,input.c_str(),-1,nullptr,0,nullptr,nullptr);std::string utf8(size_t(n>0 ? n:1),'\0');
        if(n)WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,input.c_str(),-1,utf8.data(),n,nullptr,nullptr);
        std::string error;
        if(n && owner.setDocument(std::string_view(utf8.data(),size_t(n-1)),-1,-1,&error)){SetWindowTextW(status,L"Lyrics saved in plugin state.");seenRevision=owner.version();}
        else if(!error.empty())SetWindowTextW(status,wide(error.c_str()).c_str());
        else SetWindowTextW(status,L"Not saved yet: limit is 12 lines, 512 characters per line. Please shorten the text.");
    }
}
#endif
}

#ifdef STIMMVERK_USE_VSTGUI
static Steinberg::ModuleInitializer initVstGui([]{VSTGUI::init(Steinberg::getPlatformModuleHandle());});
static Steinberg::ModuleTerminator exitVstGui([]{VSTGUI::exit();});
#else
bool InitModule(){return true;}
bool DeinitModule(){return true;}
#endif
BEGIN_FACTORY_DEF("Volgastimme", "https://github.com/alexknip-producer/Stimmverk", "")
DEF_CLASS2(INLINE_UID_FROM_FUID(voice::classID),PClassInfo::kManyInstances,kVstAudioEffectClass,
    "Stimmverk",0,"Instrument|Synth", STIMMVERK_VERSION,kVstVersionString,voice::Plugin::create)
END_FACTORY
