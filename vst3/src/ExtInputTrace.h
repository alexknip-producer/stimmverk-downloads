// SPDX-License-Identifier: GPL-3.0-only
// Windows diagnostic build only. The audio callback accumulates levels in
// instance storage. File I/O is confined to inactive/component teardown.
#pragma once
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <windows.h>

namespace voice {
struct ExtInputTrace {
    struct Pass {
        uint64_t calls=0, noBus=0, flagged[2]{}, nonzeroFlagged[2]{}, nullBuffer[2]{};
        uint64_t active=0, inactive=0, audioMode=0, mono=0, stereo=0, samples64=0, events=0;
        int minFrames=INT_MAX, maxFrames=0;
        float input[2]{}, limited[2]{}, wide[2]{}, output[2]{};
        void native(const float *l,const float *r,const float *hl,const float *hr) {
            for(int i=0;i<JV_BLOCK;++i) {
                limited[0]=std::max(limited[0],std::abs(l[i]));
                limited[1]=std::max(limited[1],std::abs(r[i]));
                wide[0]=std::max(wide[0],std::abs(hl[i]));
                wide[1]=std::max(wide[1],std::abs(hr[i]));
            }
        }
    };
    Pass passes[4]{};
    unsigned starts=0, stops=0;
    inline static std::atomic<unsigned> serial{0};
    unsigned instance=++serial;
    Pass& block(const Steinberg::Vst::ProcessData& d,int activation,bool audio) {
        auto& p=passes[d.processMode>=0 && d.processMode<3 ? d.processMode:3];
        ++p.calls;p.audioMode+=audio;p.active+=activation==1;p.inactive+=activation==0;
        p.events+=d.inputEvents ? d.inputEvents->getEventCount():0;
        p.minFrames=std::min(p.minFrames,int(d.numSamples));p.maxFrames=std::max(p.maxFrames,int(d.numSamples));
        p.samples64+=d.symbolicSampleSize==Steinberg::Vst::kSample64;
        if(!d.inputs || d.numInputs<1 || d.inputs[0].numChannels<=0){++p.noBus;return p;}
        const auto& bus=d.inputs[0];p.mono+=bus.numChannels==1;p.stereo+=bus.numChannels==2;
        for(int ch=0;ch<std::min(2,int(bus.numChannels));++ch) {
            p.flagged[ch]+=(bus.silenceFlags>>ch)&1;
            p.nullBuffer[ch]+= d.symbolicSampleSize==Steinberg::Vst::kSample64 ?
                !bus.channelBuffers64 || !bus.channelBuffers64[ch] : !bus.channelBuffers32 || !bus.channelBuffers32[ch];
        }
        return p;
    }
    void flush(int setupMode,double rate) noexcept {
        if(!passes[0].calls && !passes[1].calls && !passes[2].calls && !passes[3].calls)return;
        try {
            auto base=_wgetenv(L"LOCALAPPDATA");if(!base)return;
            auto dir=std::filesystem::path(base)/L"STIMMVERK"/L"ExtInTrace";
            std::filesystem::create_directories(dir);
            auto path=dir/("ext-in-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(instance)+".txt");
            std::ofstream out(path,std::ios::app);
            for(int mode=0;mode<4;++mode) {
                auto& p=passes[mode];if(!p.calls)continue;
                out<<std::setprecision(7)<<"setupMode="<<setupMode<<" processMode="<<mode<<" rate="<<rate
                   <<" starts="<<starts<<" stops="<<stops<<" callbacks="<<p.calls<<" frames="<<p.minFrames<<".."<<p.maxFrames
                   <<" fp64="<<p.samples64<<" sidechainActive="<<p.active<<" sidechainInactive="<<p.inactive
                   <<" missingBus="<<p.noBus<<" mono="<<p.mono<<" stereo="<<p.stereo<<" extAudioAtBlockStart="<<p.audioMode
                   <<" events="<<p.events<<" flaggedBlocksLR="<<p.flagged[0]<<","<<p.flagged[1]
                   <<" nullBuffersLR="<<p.nullBuffer[0]<<","<<p.nullBuffer[1]
                   <<" nonzeroFlaggedSamplesLR="<<p.nonzeroFlagged[0]<<","<<p.nonzeroFlagged[1]
                   <<" inputPeakLR="<<p.input[0]<<","<<p.input[1]<<" nativePeakLR="<<p.limited[0]<<","<<p.limited[1]
                   <<" nativeHFPeakLR="<<p.wide[0]<<","<<p.wide[1]<<" outputPeakLR="<<p.output[0]<<","<<p.output[1]<<"\n";
                p=Pass{};
            }
            starts=stops=0;
        } catch(const std::exception&) { /* Diagnostics cannot interrupt host teardown. */ }
    }
};
}
