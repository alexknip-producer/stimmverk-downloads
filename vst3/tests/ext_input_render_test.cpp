/* SPDX-License-Identifier: GPL-3.0-only */
#include "../src/Plugin.cpp"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <filesystem>
#include <future>
#include <type_traits>
#include <vector>

using namespace voice;
using Stereo = std::array<float, 2>;

// A second VST3 processor supplies the same MIDI-triggered carrier either live
// in the host graph or as a captured stereo float WAV on an audio track.
class InstrumentSend {
    Plugin *source=new Plugin(733);
    EventList notes;
    AudioBusBuffers output{};
    ProcessData data{};
    bool first=true;
public:
    InstrumentSend(int mode,int rate,int block) {
        assert(source->initialize(nullptr)==kResultOk);
        auto stereo=SpeakerArr::kStereo;
        assert(source->setBusArrangements(nullptr,0,&stereo,1)==kResultOk);
        assert(source->activateBus(kAudio,kOutput,0,true)==kResultOk);
        assert(source->activateBus(kEvent,kInput,0,true)==kResultOk);
        ProcessSetup setup{mode,kSample32,block,double(rate)};
        assert(source->setupProcessing(setup)==kResultOk);
        assert(source->setDocument("#EN a"));
        assert(source->setActive(true)==kResultOk && source->setProcessing(true)==kResultOk);
        output.numChannels=2;
        data.processMode=mode;data.symbolicSampleSize=kSample32;
        data.numOutputs=1;data.outputs=&output;data.inputEvents=&notes;
    }
    void process(float *left,float *right,int frames) {
        notes.clear();
        if(first) {
            Event note{};note.type=Event::kNoteOnEvent;note.noteOn.noteId=1;
            note.noteOn.pitch=52;note.noteOn.velocity=.9f;notes.addEvent(note);
            first=false;
        }
        float *channels[]={left,right};output.channelBuffers32=channels;data.numSamples=frames;
        assert(source->process(data)==kResultOk);
    }
    ~InstrumentSend(){source->setProcessing(false);source->setActive(false);source->terminate();source->release();}
};

static std::vector<Stereo> recordedSend(int rate) {
    std::vector<Stereo> take(rate);
    InstrumentSend source(kRealtime,rate,127);
    float l[127],r[127];
    for(int at=0;at<rate;at+=127) {
        int n=std::min(127,rate-at);source.process(l,r,n);
        for(int i=0;i<n;++i) take[at+i]={l[i],r[i]};
    }
    auto path=std::filesystem::current_path()/"ext-input-test-take.wav";
    {
        std::ofstream wav(path,std::ios::binary);
        auto word=[&](uint32_t x,int bytes){for(int i=0;i<bytes;++i)wav.put(char(x>>(8*i)));};
        wav.write("RIFF",4);word(36+rate*8,4);wav.write("WAVEfmt ",8);word(16,4);
        word(3,2);word(2,2);word(rate,4);word(rate*8,4);word(8,2);word(32,2);
        wav.write("data",4);word(rate*8,4);wav.write(reinterpret_cast<const char*>(take.data()),rate*8);assert(wav);
    }
    std::ifstream wav(path,std::ios::binary);wav.seekg(44);std::vector<Stereo> playback(rate);
    assert(wav.read(reinterpret_cast<char*>(playback.data()),rate*8));wav.close();
    std::filesystem::remove(path);return playback;
}

struct Performance {
    int rate, model, channels;
    double textMode;
    bool switchToAudio = false;
    double edge = .5;
};

// A held vowel articulates a chord. The carrier drops out and returns while
// the key is down. Only the right side of the stereo send drops out early.
template<class Sample>
static std::vector<Stereo> render(const Performance& take, int mode, int blockSize, const std::vector<Stereo>* recording=nullptr,
                                        bool instrument=false, bool staleFlags=false, bool deactivate=false, bool nullBuffers=false) {
    constexpr int precision = std::is_same_v<Sample, double> ? kSample64 : kSample32;
    Plugin* plugin = new Plugin(321);
    assert(plugin->initialize(nullptr) == kResultOk);
    auto inputLayout = take.channels == 1 ? SpeakerArr::kMono : SpeakerArr::kStereo;
    auto outputLayout = SpeakerArr::kStereo;
    const int numInputs = take.channels ? 1 : 0;
    assert(plugin->setBusArrangements(numInputs ? &inputLayout : nullptr, numInputs, &outputLayout, 1) == kResultOk);
    assert(plugin->activateBus(kAudio, kInput, 0, numInputs != 0) == kResultOk);
    assert(plugin->activateBus(kAudio, kOutput, 0, true) == kResultOk);
    assert(plugin->activateBus(kEvent, kInput, 0, true) == kResultOk);
    if(deactivate) assert(plugin->activateBus(kAudio,kInput,0,false)==kResultOk);
    ProcessSetup setup{mode, precision, blockSize, double(take.rate)};
    assert(plugin->setupProcessing(setup) == kResultOk);
    assert(plugin->setDocument(automaticSpeech(take.textMode) ? "#EN #SR1000 /500a" : "#EN a"));
    assert(plugin->setParamNormalized(controlID(Vtrx), jv_vtrx_normalized(take.model)) == kResultOk);
    assert(plugin->setParamNormalized(controlID(ExtInput), take.switchToAudio ? 0 : 1) == kResultOk);
    assert(plugin->setParamNormalized(controlID(Newspeak), take.textMode) == kResultOk);
    assert(plugin->setParamNormalized(controlID(Breath), 0) == kResultOk);
    assert(plugin->setParamNormalized(controlID(Buzz), take.edge) == kResultOk);
    assert(plugin->setActive(true) == kResultOk);
    assert(plugin->setProcessing(true) == kResultOk);

    std::vector<Sample> inLeft(blockSize), inRight(blockSize), outLeft(blockSize), outRight(blockSize);
    Sample* inputs[] = {inLeft.data(), inRight.data()};
    Sample* outputs[] = {outLeft.data(), outRight.data()};
    AudioBusBuffers in{}, out{};
    in.numChannels = take.channels;
    out.numChannels = 2;
    if constexpr (precision == kSample64) {
        in.channelBuffers64 = inputs;
        out.channelBuffers64 = outputs;
    } else {
        in.channelBuffers32 = inputs;
        out.channelBuffers32 = outputs;
    }
    ProcessData data{};
    data.processMode = mode;
    data.symbolicSampleSize = precision;
    data.numInputs = numInputs;
    data.numOutputs = 1;
    data.inputs = numInputs ? &in : nullptr;
    data.outputs = &out;
    EventList notes;
    data.inputEvents = &notes;
    ProcessContext context{};
    context.state = ProcessContext::kPlaying;
    context.sampleRate = take.rate;
    data.processContext = &context;

    std::vector<Stereo> audio(take.rate);
    const int keyDown = take.rate / 32 + 7, keyUp = take.rate * 3 / 4 + 3;
    const int switchAt = take.rate / 8 + 13;
    std::unique_ptr<InstrumentSend> send;
    if(instrument) send=std::make_unique<InstrumentSend>(mode,take.rate,blockSize);
    std::vector<float> sendLeft(blockSize),sendRight(blockSize);
    if(instrument || recording) data.processContext=nullptr;
    if(nullBuffers) inputs[0]=inputs[1]=nullptr;
    auto callbacks=[&] {
    int callback=0;
    for (int start = 0; start < take.rate; start += data.numSamples) {
        const int varying[]={1,63,blockSize,127,17};
        const int frames=(instrument || recording) ? std::min(blockSize,varying[callback++%5]) : blockSize;
        data.numSamples = std::min(frames, take.rate - start);
        const int end = start + data.numSamples;
        context.projectTimeSamples = start;
        notes.clear();
        for (int edge : {keyDown, keyUp}) {
            if (edge < start || edge >= end) continue;
            Event event{};
            event.sampleOffset = edge - start;
            if (edge == keyDown) {
                event.type = Event::kNoteOnEvent;
                event.noteOn.pitch = 60;
                event.noteOn.velocity = .8f;
                event.noteOn.noteId = 1;
            } else {
                event.type = Event::kNoteOffEvent;
                event.noteOff.pitch = 60;
                event.noteOff.noteId = 1;
            }
            notes.addEvent(event);
        }
        ParameterChanges changes;
        if (take.switchToAudio && switchAt >= start && switchAt < end) {
            int32 queue = 0, point = 0;
            changes.addParameterData(controlID(ExtInput), queue)->addPoint(switchAt - start, 1, point);
        }
        data.inputParameterChanges = &changes;
        for (int i = 0; i < data.numSamples; ++i) {
            const double t = double(start + i) / take.rate;
            const double phase = 6.283185307179586 * t;
            inLeft[i] = t >= .35 && t < .58 ? 0.f : float(.12*(std::sin(220*phase) + std::sin(330*phase)));
            inRight[i] = t >= .22 && t < .58 ? 0.f : float(.12*(std::sin(277.18*phase) + std::sin(415.30*phase)));
        }
        if(send) send->process(sendLeft.data(),sendRight.data(),data.numSamples);
        if(send || recording) for(int i=0;i<data.numSamples;++i) {
            inLeft[i]=send ? sendLeft[i]:(*recording)[start+i][0];
            inRight[i]=send ? sendRight[i]:(*recording)[start+i][1];
        }
        in.silenceFlags = 0;
        if (mode == kOffline && !nullBuffers) {
            for (int ch = 0; ch < in.numChannels; ++ch)
                if (std::all_of(inputs[ch], inputs[ch] + data.numSamples, [](Sample s) { return s == 0; }))
                    in.silenceFlags |= uint64(1) << ch;
        }
        if(staleFlags) in.silenceFlags=(uint64(1)<<take.channels)-1;
        assert(plugin->process(data) == kResultOk);
        for (int ch = 0; ch < out.numChannels; ++ch) {
            bool silent = std::all_of(outputs[ch], outputs[ch] + data.numSamples, [](Sample s) { return s == 0; });
            assert(silent == bool(out.silenceFlags & (uint64(1) << ch)));
        }
        for (int i = 0; i < data.numSamples; ++i) {
            assert(std::isfinite(outLeft[i]) && std::isfinite(outRight[i]));
            audio[start + i] = {float(outLeft[i]), float(outRight[i])};
        }
    }
    };
    if(mode==kRealtime) callbacks();
    else std::async(std::launch::async, callbacks).get(); // GUI/setup thread differs from render worker
    plugin->setProcessing(false);
    plugin->setActive(false);
    plugin->terminate();
    plugin->release();
    return audio;
}

static double peak(const std::vector<Stereo>& audio, int ch, double from, double to) {
    double value = 0;
    for (size_t i = size_t(audio.size()*from); i < size_t(audio.size()*to); ++i)
        value = std::max(value, std::abs(double(audio[i][ch])));
    return value;
}

int main() {
    const auto recorded=recordedSend(48000);
    for(int channels : {1,2}) {
        const Performance take{48000,JV_VTRX_VT06,channels,0.};
        auto reference=render<float>(take,kRealtime,127,&recorded);
        assert(peak(reference,0,.12,.20)>1.e-4);
        auto silent=render<double>(take,kOffline,2048,&recorded,false,false,true);
        assert(peak(silent,0,.12,.20)<1.e-6);
        assert(render<double>(take,kOffline,2048,&recorded,false,true,false,true)==silent);
        for(int mode : {kRealtime,kPrefetch,kOffline}) {
            assert(render<double>(take,mode,2048,&recorded)==reference);
            assert(render<float>(take,mode,512,nullptr,true)==reference);
            assert(render<double>(take,mode,2048,&recorded,false,true)==reference);
            assert(render<float>(take,mode,512,nullptr,true,true)==reference);
        }
    }
    for (int model = 0; model < JV_VTRX_COUNT; ++model) {
        for (double mode : {0., speakValue, robotValue, 1.}) {
            for (int rate : {44100, 48000, 96000}) {
                for (int channels : {1, 2}) {
                    const Performance take{rate, model, channels, mode};
                    std::fprintf(stderr, "model %d, text %.2f, %d Hz, %d ch\n", model, mode, rate, channels);
                    const auto live = render<float>(take, kRealtime, 127);
                    const auto bounce = render<double>(take, kOffline, 4096);
                    assert(live == bounce);
                    if (!jv_voice_available(model)) {
                        for (auto frame : bounce) assert(frame[0]==0 && frame[1]==0);
                        continue;
                    }
                    for (int ch : {0, 1}) {
                        assert(peak(bounce, ch, 0, .03) == 0);
                        assert(peak(bounce, ch, .12, .20) > 1.e-4);
                        assert(peak(bounce, ch, .52, .57) < 1.e-6);
                        assert(peak(bounce, ch, .63, .71) > 1.e-4);
                        assert(peak(bounce, ch, .95, 1.) < 1.e-6);
                    }
                    if (channels == 1) {
                        for (auto frame : bounce) assert(frame[0] == frame[1]);
                    } else {
                        assert(peak(bounce, 0, .31, .34) > 1.e-4);
                        assert(peak(bounce, 1, .31, .34) < 1.e-6);
                    }
                }
            }
        }
        const auto disconnected = render<double>({48000, model, 0, 0.}, kOffline, 2048);
        for (int ch : {0, 1}) assert(peak(disconnected, ch, .3, .7) < 1.e-6);
        // The right tract must inherit the sounding internal voice on the
        // automation sample, including its Edge filter history.
        for (double edge : {.3, .5, .85}) {
            const Performance take{48000, model, 1, 0., true, edge};
            const auto bounce = render<float>(take, kOffline, 2048);
            for (auto frame : bounce) assert(frame[0] == frame[1]);
        }
    }
}
