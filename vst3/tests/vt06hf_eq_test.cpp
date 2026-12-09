/* SPDX-License-Identifier: GPL-3.0-only */
#include "VoiceData.h"
#include "FixedRateStream.h"
#include "VoiceParameters.h"
#include "engine/Vt06HfEq.h"
#include <cassert>
#include <cstdio>
#include <utility>

// Measure the actual float recurrence through the host's input/output bridge.
// Comparing with the same bridge bypassed separates EQ from interpolation loss.
static double response(double rate, double hz, bool enabled) {
    voice::FixedRateStream stream;
    stream.reset(rate);
    vt06hf_eq_history state[2][5]{};
    auto render = [&](const float* l, const float* r, float* ol, float* or_) {
        for (int i=0;i<JV_BLOCK;++i) {
            ol[i]=l[i];or_[i]=r[i];
        }
        if(enabled) {
            vt06hf_eq_process(state[0],ol,JV_BLOCK);
            vt06hf_eq_process(state[1],or_,JV_BLOCK);
        }
    };
    double energy=0;
    for (int i=0;i<int(2*rate);++i) {
        float x=float(.125*std::sin(6.283185307179586*hz*i/rate));
        auto out=stream.tick(x,0,render,true);
        assert(std::isfinite(out[0]) && out[1]==0); // independent stereo states
        if(i>=int(rate))energy+=double(out[0])*out[0];
    }
    return energy;
}

static void vt06BellResponse() {
    for (const auto point : {std::pair<double,double>{100,.099}, {1000,4.204}, {9726,8.0}, {20000,5.477}}) {
        vt06hf_eq_history history{};
        double input=0, output=0;
        for(int b=0;b<1500;++b){
            float block[JV_BLOCK];
            for(int i=0;i<JV_BLOCK;++i){
                block[i]=float(std::sin(6.283185307179586*point.first*(b*JV_BLOCK+i)/JV_SAMPLE_RATE));
                if(b>=100) input+=block[i]*block[i];
            }
            vt06_eq_section(&history,vt06_eq_bell,block,JV_BLOCK);
            if(b>=100) for(float y:block) output+=y*y;
        }
        assert(std::abs(10*std::log10(output/input)-point.second)<.01);
    }
}

static void shapeAndRates() {
    // Unattenuated shape anchors, not an exact FabFilter conformance test.
    const double hz[]={20,77,914,3048,8000,12000};
    const double db[]={25.70,12.99,-8.52,-4.24,22.39,35.78};
    for(double rate:{44100.,48000.,88200.,96000.,192000.}) {
        for(int j=0;j<6;++j) {
            double measured=10*std::log10(response(rate,hz[j],true)/response(rate,hz[j],false))+48.42392;
            std::printf("EQ %.0f Hz host, %.0f Hz tone: %.2f dB\n",rate,hz[j],measured);
            assert(std::abs(measured-db[j])<(rate==44100 ? .12:1.0));
        }
    }
    vt06hf_eq_history state[5]{};
    for(int b=0;b<7000;++b) {
        float buffer[JV_BLOCK]{};
        if(b==0)buffer[0]=1;
        vt06hf_eq_process(state,buffer,JV_BLOCK);
        for(float y:buffer)assert(std::isfinite(y) && std::abs(y)<1);
    }
    for(auto s:state)assert(s.z1==0 && s.z2==0);
}

static void stereoDrive(double edge) {
    jv_engine* engines[2]={jv_create(),jv_create()};
    for(auto* e:engines) {
        assert(e);jv_seed(e,23);jv_reset(e);
        for(int i=0;i<voice::controlCount;++i)jv_control(e,i,voice::controlDefaults[i]);
        jv_control(e,voice::Vtrx,jv_vtrx_normalized(JV_VTRX_VT06HF));
        jv_control(e,voice::ExtInput,1);jv_control(e,voice::Breath,0);
        jv_control(e,voice::Buzz,edge);jv_text(e,"a",2);jv_note_on(e,0,60,100,0,1);
    }
    double energy=0, residual=0;
    for(int b=0;b<600;++b) {
        float l[JV_BLOCK],r[JV_BLOCK],out[2][2][JV_BLOCK];
        for(int k=0;k<2;++k) {
            for(int i=0;i<JV_BLOCK;++i) {
                double t=double(b*JV_BLOCK+i)/JV_SAMPLE_RATE;
                l[i]=float((k ? 8:.125)*std::sin(6.283185307179586*340*t));
                r[i]=float((k ? 8:.125)*std::sin(6.283185307179586*1460*t));
            }
            jv_render_input(engines[k],l,r,out[k][0],out[k][1]);
        }
        for(int ch=0;ch<2;++ch)for(int i=0;i<JV_BLOCK;++i) {
            assert(std::isfinite(out[1][ch][i]));
            double difference=out[1][ch][i]-64*out[0][ch][i];
            if(edge==.5) assert(std::abs(difference)<1.e-5f);
            residual+=difference*difference;
            energy+=double(out[0][ch][i])*out[0][ch][i];
        }
    }
    assert(energy>.001);
    if(edge==1) assert(residual>energy); // driven input generates distortion
    for(auto* e:engines)jv_destroy(e);
}

static void monoStereoTransitions() {
    vt06hf_eq_history shared[2][5]{},reference[2][5]{};
    for(int b=0;b<400;++b){
        float l[JV_BLOCK],r[JV_BLOCK],expected[2][JV_BLOCK];
        for(int i=0;i<JV_BLOCK;++i){
            double t=double(b*JV_BLOCK+i)/JV_SAMPLE_RATE;
            l[i]=float(.1*std::sin(6.283185307179586*77*t));
            r[i]=b>=50 && b<150 ? float(.1*std::sin(6.283185307179586*914*t)):l[i];
            if(b>=250)l[i]=r[i]=0;
            expected[0][i]=l[i];expected[1][i]=r[i];
        }
        vt06hf_eq_stereo(shared,l,r,JV_BLOCK);
        for(int ch=0;ch<2;++ch)vt06hf_eq_process(reference[ch],expected[ch],JV_BLOCK);
        for(int i=0;i<JV_BLOCK;++i){assert(l[i]==expected[0][i]);assert(r[i]==expected[1][i]);}
    }
}

static void switchDuringNote() {
    const int models[]={JV_VTRX_VT06,JV_VTRX_VT06HF,JV_VTRX_SV01};
    for (int from : models) for (int to : models) {
        if(from==to) continue;
        for (bool release : {false, true}) for (int switchBlock : {149, 153, 162, 169}) {
            auto* e = jv_create();
            assert(e);
            jv_control(e, voice::Vtrx, jv_vtrx_normalized(from));
            jv_control(e, voice::Release, .65);
            jv_text(e, "aaaa", 5); // German sustained vowel
            jv_note_on(e, 0, 48, 105, 0, 1);
            float samples[JV_BLOCK];
            for (int block = 0; block < switchBlock; ++block) {
                if (release && block == switchBlock - 14) jv_note_off(e, 0, 48, 1);
                jv_render(e, samples);
            }
            float previous = samples[JV_BLOCK - 1], settledPeak = 0;
            jv_control(e, voice::Vtrx, jv_vtrx_normalized(to));
            for (int block = 0; block < 12; ++block) {
                jv_render(e, samples);
                for (float sample : samples) {
                    // Check the whole filter response, including block boundaries.
                    assert(std::abs(sample) < .3f && std::abs(sample - previous) < .08f);
                    previous = sample;
                    if (block >= 8) settledPeak = std::fmax(settledPeak, std::abs(sample));
                }
            }
            if (jv_voice_available(from) && jv_voice_available(to)) assert(settledPeak > .005f);
            jv_destroy(e);
        }
    }
}

static void headroom(int profile) {
    double peak=0;
    for(int note:{36,48,60,72})for(double breath:{0.,.25,1.})
    for(double carrier:{0.,.5,1.})for(double edge:{0.,.25,.5,1.}) {
        auto* e=jv_create();assert(e);jv_seed(e,42);jv_reset(e);
        for(int i=0;i<voice::controlCount;++i)jv_control(e,i,voice::controlDefaults[i]);
        jv_control(e,voice::Vtrx,jv_vtrx_normalized(profile));
        jv_control(e,voice::Breath,breath);jv_control(e,voice::Carrier,carrier);
        jv_control(e,voice::Buzz,edge);
        assert(jv_speak_start(e,"we are the robots planet rock six fresh ships",2,
                             nullptr,nullptr,1,0,note,127,1));
        float l[JV_BLOCK],r[JV_BLOCK];
        for(int b=0;b<3000;++b) {
            jv_render_stereo(e,l,r);
            for(int i=0;i<JV_BLOCK;++i) {
                assert(std::isfinite(l[i]) && std::isfinite(r[i]));
                peak=std::fmax(peak,std::fmax(std::abs(l[i]),std::abs(r[i])));
            }
        }
        jv_destroy(e);
    }
    std::printf("%s headroom: peak %.2f dBFS in 144 control/pitch cases\n",
                profile==JV_VTRX_VT06 ? "VT06" : "VT06HF",20*std::log10(peak));
    assert(peak>.1 && peak<1);
}

int main() {
    vt06BellResponse();shapeAndRates();stereoDrive(.5);stereoDrive(1);monoStereoTransitions();switchDuringNote();
    headroom(JV_VTRX_VT06);headroom(JV_VTRX_VT06HF);
    std::puts("PASS: VT06HF EQ shape, host rates, silence, linear stereo and headroom");
}
