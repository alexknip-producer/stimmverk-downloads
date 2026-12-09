/* SPDX-License-Identifier: GPL-3.0-only */
#include "PhonemeLine.h"
#include "VoiceEngine.h"
#include "VoiceParameters.h"
#include "ott_dsp.h"
#include <cassert>
#include <cmath>
#include <iostream>

// Measure pitch-synchronous power in the 1-6 kHz articulation band. Two
// high-pass stages reject the note fundamental; two low-pass stages prevent
// VT06HF's post-EQ upper shelves from dominating with out-of-band hiss.
// Also check Z with silent external excitation so noise alone cannot pass.
static double vt06HissPulse(const char* word, int note, int profile, bool silentCarrier = false) {
    auto* e = jv_create();
    assert(e);
    jv_seed(e, 23);
    jv_reset(e);
    for (int i = 0; i < voice::controlCount; ++i) jv_control(e, i, voice::controlDefaults[i]);
    jv_control(e, voice::Vtrx, jv_vtrx_normalized(profile));
    if (silentCarrier) jv_control(e, voice::ExtInput, 1);
    jv_text(e, word, 2);
    jv_note_on(e, 0, note, 105, 0, 1);
    const double radians = 6.28318530718 * 440 * std::exp2((note - 69) / 12.) / JV_SAMPLE_RATE;
    double low1 = 0, low2 = 0, low3 = 0, low4 = 0, power = 0, sine = 0, cosine = 0;
    const double highPass = 1 - std::exp(-6.28318530718 * 1000 / JV_SAMPLE_RATE);
    const double lowPass = 1 - std::exp(-6.28318530718 * 6000 / JV_SAMPLE_RATE);
    for (int block = 0; block < 230; ++block) {
        float audio[JV_BLOCK];
        jv_render(e, audio);
        for (int i = 0; i < JV_BLOCK; ++i) {
            low1 += highPass * (audio[i] - low1);
            double high = audio[i] - low1;
            low2 += highPass * (high - low2);
            low3 += lowPass * (high - low2 - low3);
            low4 += lowPass * (low3 - low4);
            high = low4;
            if (block < 64) continue;
            double phase = radians * (block * JV_BLOCK + i);
            power += high * high;
            sine += high * high * std::sin(phase);
            cosine += high * high * std::cos(phase);
        }
    }
    jv_destroy(e);
    assert(power > 0);
    return 2 * std::hypot(sine, cosine) / power;
}

int main(int argc,char **argv) {
    if (argc==2 && std::string_view(argv[1])=="--french-rules") {
        voice::Line line;
        assert(!jv_dictionaries()->fr_count);
        assert(voice::makeLine(u8"Été français",LG_FR,line));
        assert(std::string(line.sung.data())=="eitei fra~sais");
        assert(voice::makeLine(u8"E\u0301te\u0301 franc\u0327ais",LG_FR,line));
        assert(std::string(line.sung.data())=="eitei fra~sais");
        assert(voice::makeLine("Bonjour le monde",LG_FR,line));
        assert(std::string(line.sung.data())=="bo~jour le mo~de");
        assert(voice::makeLine("enfant",LG_FR,line));
        assert(std::string(line.sung.data())=="a~fa~t" && line.sourceStart[0]==0 &&
               line.sourceEnd[1]==2 && line.sourceEnd[5]==6);
        return 0;
    }
    for (int profile : {JV_VTRX_VT06, JV_VTRX_VT06HF}) {
        for (int note : {43, 55}) {
            assert(vt06HissPulse("z", note, profile) > .35);
            assert(vt06HissPulse("s", note, profile) < .30);
            assert(vt06HissPulse("z", note, profile, true) < .30);
        }
    }
    // Fast onset should not burst at the old 5 ms / 2.5 ms detector level.
    {auto* l=ott_dsp_new(44100);auto* r=ott_dsp_new(44100);assert(l && r);
     float in[64],outL[64],outR[64];double peak=0,sumsq=0;const int start=22016;
     for(int b=0;b<400;++b){for(int i=0;i<64;++i){int t=b*64+i;float amp=t>=start && t<start+441 ? .55f:.01f;in[i]=amp*std::sin(6.28318530718*1000*t/44100);}
       ott_dsp_process_stereo(l,r,in,in,outL,outR,64);
       for(int i=0;i<64;++i){int t=b*64+i;if(t>=start && t<start+221){double v=std::abs(outL[i]);peak=std::max(peak,v);sumsq+=v*v;assert(outL[i]==outR[i]);}}}
     assert(peak<2.3 && std::sqrt(sumsq/221)<.65);ott_dsp_free(l);ott_dsp_free(r);}
    voice::Line line;
    assert(voice::makeLine(u8"Привет, ёжик! Щука и любовь",4,line));
    assert(std::string(line.original.data()) == u8"Привет, ёжик! Щука и любовь");
    assert(std::string(line.sung.data()) == "privet, yozhik! shchuka i lyubov'");
    assert(line.sourceStart[8]==8 && line.sourceEnd[13]==12);
    assert(voice::makeLine(u8"И Ы Е Э вечер эхо",4,line));
    assert(std::string(line.sung.data()) == "i y e eh vecher ehkho");
    assert(voice::makeLine(u8"Эхо",5,line));assert(std::string(line.sung.data())=="ekho");
    assert(voice::makeLine(u8"Über schöne Grüße",5,line));
    assert(std::string(line.sung.data()) == "ueber schoene gruesse");
    assert(voice::makeLine(u8"Ä Ö Ü ä ö ü ß ẞ ae oe ue ss",5,line));
    assert(std::string(line.sung.data()) == "ae oe ue ae oe ue ss ss ae oe ue ss");
    // Dictionary lookup and the editor must agree across both Unicode spellings.
    const char *nfd=u8"😀 #DE scho\u0308n FU\u0308NF #RU все\u0308 И\u0306";
    voice::Line composed;
    assert(voice::makeLine(u8"😀 #DE schön FÜNF #RU всё Й",LG_EN,composed));
    assert(voice::makeLine(nfd,LG_EN,line));
    assert(line.original.data()==std::string_view(nfd));
    assert(std::string(line.sung.data())=="   schoen fuenf  vsyo j");
    assert(line.sung==composed.sung && line.languages==composed.languages);
    const size_t yo=std::string_view(line.sung.data()).find("yo");
    assert(line.sourceStart[yo]==26 && line.sourceEnd[yo+1]==28);
    for (int model=0;model<JV_VTRX_COUNT;++model) {
        std::string nfcPhones,nfdPhones;
        assert(voice::transcribeLine(composed,LG_EN,model,true,nfcPhones));
        assert(voice::transcribeLine(line,LG_EN,model,true,nfdPhones));
        assert(nfdPhones==nfcPhones);
    }
    assert(voice::makeLine(u8"#RU белый необъятный необьятный шил щит",LG_EN,line));
    for (int model=0;model<JV_VTRX_COUNT;++model) {
        const std::string open=model>=JV_VTRX_SV01 ? "[PH " : "[";
        const auto expected="#RU "+open+"RU_B E / L UH Y] "+open+"RU_N IH / O B / Y A T / N UH Y] "+
                            open+"RU_N IH / O RU_B / Y A T / N UH Y] "+open+"SH UH L] "+open+"RU_SHCH I T]";
        for (bool manual : {false,true}) {
            std::string phones;
            assert(voice::transcribeLine(line,LG_EN,model,manual,phones) && phones==expected);
            auto converted=voice::compilePhonemeLine(phones,LG_EN,model);
            assert(converted);
            const auto& playback=converted->playback;
            const auto group=std::string_view(playback.sung.data()).find(char(0xfe));
            assert(group!=std::string_view::npos && (playback.languages[group]&127)==LG_RU);
        }
    }
    assert(voice::makeLine(u8"мама",LG_RU,line));
    std::string legacy;
    assert(voice::transcribeLine(line,LG_RU,JV_VTRX_SV01,true,legacy,true) && legacy=="[M AH / M AH]");
    auto frenchPhones=[&](const char *text) {
        assert(voice::makeLine(text,LG_FR,line));
        unsigned at=0,first=0,last=0;
        char phones[512];
        assert(jv_next_phonemes(line.sung.data(),line.languages.data(),LG_FR,JV_VTRX_OFF,
                                1,&at,&first,&last,phones,sizeof phones)==1);
        return std::string(phones);
    };
    assert(frenchPhones(u8"Été")=="[E / T E]");
    assert(frenchPhones(u8"E\u0301te\u0301")=="[E / T E]");
    assert(frenchPhones("disent")=="[D I Z]");
    assert(frenchPhones("disant")=="[D I / Z AH NM]");
    assert(frenchPhones("sans")=="[S AH NM]" && frenchPhones("sens")=="[S AH NM S]");
    assert(frenchPhones("votre")=="[V AO T RT]" && frenchPhones(u8"vôtre")=="[V O T RT]");
    assert(frenchPhones(u8"L’HOMME")=="[L AO M]");
    assert(frenchPhones("dix-huit")=="[D I Z / Y I T]");
    const auto twentyOne=frenchPhones("vingt et un");
    assert(twentyOne==frenchPhones("vingt-et-un"));
    assert(voice::makeLine("a~",LG_FR,line) && std::string(line.sung.data())=="a~");
    const auto *dict=jv_dictionaries();
    assert(dict->fr_count==2072);
    for(size_t i=0;i<dict->fr_count;++i) {
        const char *word=dict->fr[i].key;
        assert(jv_fr_find(word,std::strlen(word),nullptr)==int(i));
        assert(voice::makeLine(word,LG_FR,line));
        assert((uint8_t)line.sung[0]==JV_FR_WORD && std::strlen(line.sung.data())==JV_FR_WORD_BYTES);
    }
    assert(voice::makeLine(u8"Привет, помятая!",4,line));
    assert(std::string(line.sung.data()) == "privet, pomyataya!");
    assert(voice::makeLine(u8"enfant",6,line));
    assert((uint8_t)line.sung[0]==JV_FR_WORD && line.sourceStart[0]==0 && line.sourceEnd[JV_FR_WORD_BYTES-1]==6);
    assert(voice::makeLine(u8"😀 привет",4,line));
    assert(std::string(line.sung.data())=="  privet" && line.sourceStart[2]==3 && line.sourceEnd[7]==9);
    std::string longRussian;
    for (int i=0;i<512;++i) longRussian += u8"щ";
    assert(voice::makeLine(longRussian,4,line));
    assert(std::strlen(line.sung.data()) == 2048);
    assert(!voice::makeLine(longRussian+u8"а",4,line));
    assert(voice::makeLine(std::string(512,'a'),2,line));
    assert(!voice::makeLine(std::string(513,'a'),2,line));
    assert(!voice::makeLine("\xC0\x80",4,line));
    jv_engine* a = jv_create();
    jv_engine* b = jv_create();
    assert(a && b);
    // The text, language and speed buffers must all reach the last expanded byte.
    {
        std::string text(2046,' ');text+="me";
        std::vector<unsigned char> languages(text.size(),2);
        std::vector<unsigned short> speeds(text.size(),100);
        jv_text_languages(a,text.c_str(),2,languages.data(),speeds.data());
        jv_note_on(a,0,60,100,0,1);
        unsigned first=0,last=0;
        assert(jv_word_span(a,&first,&last) && first==2046 && last==2048);
        jv_reset(a);
    }
    // Cursor offsets must remain correct across many short words.
    {std::string text;for(int k=0;k<120;++k)text+="a ";text+="me";
     jv_text(a,text.c_str(),2);
     for(int k=0;k<121;++k)jv_note_on(a,0,60,100,0,k);
     unsigned start=0,end=0;assert(jv_word_span(a,&start,&end) && start==240 && end==242);jv_reset(a);}
    jv_text(a,"privet mir",4);
    jv_text(b,"privet mir",4);
    for (int i=0;i<8;++i) {
        jv_note_on(a,0,48+i*3,100,i>0,i);
        jv_note_on(b,0,48+i*3,100,i>0,i);
    }
    assert(jv_active(a)==8);
    float x[JV_BLOCK],y[JV_BLOCK]; double energy=0;
    for (int block=0;block<300;++block) {
        jv_render(a,x); jv_render(b,y);
        for(int i=0;i<JV_BLOCK;++i) { assert(x[i]==y[i]); assert(std::isfinite(x[i])); energy+=x[i]*x[i]; }
    }
    assert(energy>0.01);
    // Editing the cursor must leave existing voices untouched.
    jv_text(a,"drugaya stroka",4);
    for(int block=0;block<100;++block) {
        jv_render(a,x);jv_render(b,y);
        for(int i=0;i<JV_BLOCK;++i) assert(x[i]==y[i]);
    }
    for(int i=0;i<8;++i) jv_note_off(a,0,48+i*3,i);
    for(int block=0;block<1000;++block) jv_render(a,x);
    assert(jv_active(a)==0);
    jv_note_on(a,0,60,100,0,101); jv_note_on(a,0,60,100,1,102);
    jv_note_off(a,0,60,101);
    for(int block=0;block<1000;++block) jv_render(a,x);
    assert(jv_active(a)==1);
    jv_panic(a); assert(jv_active(a)==0);
    // Every preview language, including the extended phonetic readers.
    for(int lang=1;lang<=9;++lang) {
        jv_text(a,lang==5 ? "liebe herz" : lang==6 ? "amour chanson" : "la luna",lang);
        jv_note_on(a,0,60,100,0,1);
        for(int block=0;block<80;++block) {jv_render(a,x);for(float v:x) assert(std::isfinite(v));}
        jv_panic(a);
    }
    // Every requested timbre control must affect the rendered signal.
    for(int control=0;control<6;++control) {
        jv_reset(a);jv_reset(b);
        for(int i=0;i<voice::controlCount;++i){jv_control(a,i,voice::controlDefaults[i]);jv_control(b,i,voice::controlDefaults[i]);}
        jv_control(b,control,control==voice::Buzz || control==voice::Artic ? 0:1);
        jv_text(a,"shchuka zhizn",4);jv_text(b,"shchuka zhizn",4);
        jv_note_on(a,0,60,100,0,1);jv_note_on(b,0,60,100,0,1);
        double difference=0;
        for(int block=0;block<300;++block){jv_render(a,x);jv_render(b,y);for(int i=0;i<JV_BLOCK;++i){assert(std::isfinite(y[i]));difference+=std::abs(x[i]-y[i]);}}
        assert(difference>.001);
    }
    // A single MIDI note creates the configured unison stack; Note Off releases all layers.
    // Grain keeps the zero setting unchanged and continuously changes sibilance.
    for(double amount:{.3,.7,1.0}){
        jv_seed(a,1234);jv_seed(b,1234);jv_reset(a);jv_reset(b);
        jv_control(b,voice::Grain,amount);jv_text(a,"sh",4);jv_text(b,"sh",4);
        jv_note_on(a,0,60,100,0,1);jv_note_on(b,0,60,100,0,1);double difference=0,energy=0,base=0;
        for(int k=0;k<700;++k){jv_render(a,x);jv_render(b,y);for(int i=0;i<JV_BLOCK;++i){assert(std::isfinite(y[i]));difference+=(x[i]-y[i])*(x[i]-y[i]);base+=x[i]*x[i];energy+=y[i]*y[i];}}
        assert(difference>base*(amount==1.0 ? .1:.02) && energy>.0001);
    }
    // Formant Decouple audibly changes unison layers with no pitch detuning.
    jv_seed(a,1234);jv_seed(b,1234);jv_reset(a);jv_reset(b);
    for(auto* e:{a,b}){jv_control(e,voice::Unison,1);jv_control(e,voice::Voices,4.0/63);jv_text(e,"aaaa",2);}
    jv_control(b,voice::Bloom,1.0/6);jv_note_on(a,0,60,100,0,1);jv_note_on(b,0,60,100,0,1);
    {double difference=0;for(int k=0;k<200;++k){jv_render(a,x);jv_render(b,y);for(int i=0;i<JV_BLOCK;++i)difference+=std::abs(x[i]-y[i]);}assert(difference>.01);}
    // Squash affects the stereo mix, and turning it off restores exact dry output.
    jv_seed(a,1234);jv_seed(b,1234);jv_reset(a);jv_reset(b);
    for(auto* e:{a,b}){jv_text(e,"aaaa",2);jv_note_on(e,0,60,100,0,1);}
    jv_control(b,voice::Squash,.6);double squashDiff=0;
    for(int k=0;k<250;++k){jv_render(a,x);jv_render(b,y);for(int i=0;i<JV_BLOCK;++i){assert(std::isfinite(y[i]));squashDiff+=std::abs(x[i]-y[i]);}}
    assert(squashDiff>.01);jv_control(b,voice::Squash,0);
    for(int k=0;k<10;++k){jv_render(a,x);jv_render(b,y);for(int i=0;i<JV_BLOCK;++i)assert(x[i]==y[i]);}
    for(int nv=1;nv<=8;++nv) {
        jv_reset(a);jv_text(a,"la",2);jv_control(a,voice::Voices,(nv-1)/63.0);jv_control(a,voice::Unison,1);
        jv_note_on(a,0,60,100,0,77);assert(jv_active(a)==nv);assert(jv_position(a)==1);
        jv_note_off(a,0,60,77);for(int k=0;k<1000;++k)jv_render(a,x);assert(jv_active(a)==0);
    }
    // Shared unison rebalances at note-on and never grows old notes at note-off.
    jv_reset(a);jv_text(a,"la la la la",2);jv_control(a,voice::Voices,31.0/63);
    jv_control(a,voice::Unison,1);jv_control(a,voice::Unison2,1);
    jv_note_on(a,0,60,100,0,101);assert(jv_active(a)==32);
    jv_note_on(a,0,64,100,1,102);assert(jv_active(a)==32);
    jv_note_on(a,0,67,100,1,103);assert(jv_active(a)==30);
    jv_note_off(a,0,67,103);for(int k=0;k<1000;++k)jv_render(a,x);assert(jv_active(a)==20);
    jv_note_off(a,0,64,102);for(int k=0;k<1000;++k)jv_render(a,x);assert(jv_active(a)==10);
    jv_note_on(a,0,69,100,0,104);assert(jv_active(a)==26);
    jv_note_off(a,0,69,104);for(int k=0;k<1000;++k)jv_render(a,x);assert(jv_active(a)==10);
    jv_note_off(a,0,60,101);for(int k=0;k<1000;++k)jv_render(a,x);assert(jv_active(a)==0);
    // Green unison shares up to 64 live layers and preserves up to 64 releases.
    jv_reset(a);jv_text(a,"la la la la",2);jv_control(a,voice::Voices,1);
    jv_control(a,voice::Release,.7);jv_control(a,voice::Unison,1);jv_control(a,voice::Unison2,1);jv_control(a,voice::Unison3,1);
    jv_note_on(a,0,60,100,0,401);assert(jv_active(a)==64);
    for(int k=0;k<30;++k)jv_render(a,x);
    jv_note_on(a,0,64,100,1,402);assert(jv_active(a)==96);
    jv_note_on(a,0,67,100,1,403);assert(jv_active(a)==117);
    jv_note_on(a,0,71,100,1,404);assert(jv_active(a)==128);
    jv_note_off(a,0,60,401);jv_note_off(a,0,64,402);jv_note_off(a,0,67,403);jv_note_off(a,0,71,404);
    for(int k=0;k<8000 && jv_active(a);++k)jv_render(a,x);assert(jv_active(a)==0);
    // A whole 64-layer release survives alongside the next 64-layer note,
    // including beyond the old 4 ms replacement-fade limit.
    jv_reset(a);jv_text(a,"la la",2);jv_control(a,voice::Voices,1);jv_control(a,voice::Release,.7);
    jv_control(a,voice::Unison,1);jv_control(a,voice::Unison2,1);jv_control(a,voice::Unison3,1);
    jv_note_on(a,0,60,100,0,409);for(int k=0;k<40;++k)jv_render(a,x);
    jv_note_off(a,0,60,409);jv_note_on(a,0,64,100,0,410);assert(jv_active(a)==128);
    for(int k=0;k<10;++k)jv_render(a,x);assert(jv_active(a)==128);
    jv_note_off(a,0,64,410);for(int k=0;k<8000 && jv_active(a);++k)jv_render(a,x);assert(jv_active(a)==0);
    // Sustain keeps the old note alive alongside the following one.
    jv_reset(a);jv_text(a,"la la",2);jv_control(a,voice::Voices,7.0/63);jv_control(a,voice::Release,.7);
    jv_control(a,voice::Unison,1);jv_control(a,voice::Unison2,1);jv_control(a,voice::Unison3,1);
    jv_note_on(a,0,60,100,0,405);for(int k=0;k<30;++k)jv_render(a,x);
    jv_sustain(a,0,1);jv_note_off(a,0,60,405);jv_note_on(a,0,64,100,0,406);assert(jv_active(a)==12);
    jv_sustain(a,0,0);jv_note_off(a,0,64,406);for(int k=0;k<8000 && jv_active(a);++k)jv_render(a,x);assert(jv_active(a)==0);
    // Mono also keeps the old release when a new note arrives.
    jv_reset(a);jv_text(a,"la la",2);jv_control(a,voice::Voices,3.0/63);jv_control(a,voice::Release,.7);
    jv_control(a,voice::Unison,1);jv_control(a,voice::Unison2,1);jv_control(a,voice::Unison3,1);jv_control(a,voice::Mono,1);
    jv_note_on(a,0,60,100,0,407);for(int k=0;k<30;++k)jv_render(a,x);
    jv_note_on(a,0,64,100,0,408);assert(jv_active(a)==8);
    jv_note_off(a,0,64,408);for(int k=0;k<8000 && jv_active(a);++k)jv_render(a,x);assert(jv_active(a)==0);
    // Sustain keeps the first note in the sharing calculation.
    jv_reset(a);jv_text(a,"la la",2);jv_control(a,voice::Voices,7.0/63);jv_control(a,voice::Unison,1);jv_control(a,voice::Unison2,1);
    jv_note_on(a,0,60,100,0,201);jv_sustain(a,0,1);jv_note_off(a,0,60,201);
    jv_note_on(a,0,64,100,0,202);assert(jv_active(a)==8);
    jv_sustain(a,0,0);for(int k=0;k<1000;++k)jv_render(a,x);assert(jv_active(a)==4);
    jv_note_off(a,0,64,202);for(int k=0;k<1000;++k)jv_render(a,x);assert(jv_active(a)==0);
    // When there are more notes than layers, steal the oldest complete note.
    jv_reset(a);jv_text(a,"la la",2);jv_control(a,voice::Voices,0);jv_control(a,voice::Unison,1);jv_control(a,voice::Unison2,1);
    jv_note_on(a,0,60,100,0,301);jv_note_on(a,0,64,100,1,302);assert(jv_active(a)==1);
    jv_note_off(a,0,60,301);for(int k=0;k<200;++k)jv_render(a,x);assert(jv_active(a)==1);
    jv_note_off(a,0,64,302);for(int k=0;k<1000;++k)jv_render(a,x);assert(jv_active(a)==0);
    jv_reset(a);jv_reset(b);jv_text(a,"la",2);jv_text(b,"la",2);
    jv_note_on(a,0,60,100,0,1);jv_note_on(b,0,60,100,0,1);
    jv_control(a,voice::Image,1);jv_control(b,voice::Detune,1);
    float left[JV_BLOCK],right[JV_BLOCK];double stereo=0,detune=0;
    for(int k=0;k<100;++k){jv_render_stereo(a,left,right);jv_render(b,y);for(int i=0;i<JV_BLOCK;++i){stereo+=std::abs(left[i]-right[i]);detune+=std::abs(left[i]-y[i]);}}
    assert(stereo>.01);
    jv_reset(a);jv_reset(b);jv_text(a,"la",2);jv_text(b,"la",2);
    jv_note_on(a,0,60,100,0,1);jv_note_on(b,0,60,100,0,1);jv_control(b,voice::Detune,1);
    detune=0;
    for(int k=0;k<100;++k){jv_render(a,x);jv_render(b,y);for(int i=0;i<JV_BLOCK;++i)detune+=std::abs(x[i]-y[i]);}
    assert(detune>.01);
    jv_control(a,voice::Voices,0);jv_note_on(a,0,62,100,0,2);assert(jv_active(a)==1);
    // Divide adds an octave-down copy of the selected internal carrier.
    for(double carrier:{0.0,.5,1.0}){
        jv_seed(a,1234);jv_seed(b,1234);jv_reset(a);jv_reset(b);
        for(auto* e:{a,b}){jv_control(e,voice::Buzz,1);jv_control(e,voice::Breath,0);jv_control(e,voice::Carrier,carrier);jv_text(e,"aaaa",2);}
        jv_control(b,voice::Divide,1);jv_note_on(a,0,60,100,0,1);jv_note_on(b,0,60,100,0,1);
        double delta=0,re=0,im=0;int sample=0;
        for(int k=0;k<400;++k){jv_render(a,x);jv_render(b,y);for(int i=0;i<JV_BLOCK;++i,++sample){
            assert(std::isfinite(y[i]));if(k>100){double d=y[i]-x[i];delta+=d*d;
                double phase=6.283185307179586*130.81278265*sample/JV_SAMPLE_RATE;re+=d*std::cos(phase);im+=d*std::sin(phase);}}}
        assert(delta>1e-5 && re*re+im*im>1e-4);
    }
    // The second half adds the upper octave in the normal mode while
    // the sub stays at its midpoint level.
    for(double carrier:{0.0,.5,1.0}){
        jv_seed(a,1234);jv_seed(b,1234);jv_reset(a);jv_reset(b);
        for(auto* e:{a,b}){jv_control(e,voice::Buzz,.5);jv_control(e,voice::Breath,0);jv_control(e,voice::Carrier,carrier);jv_text(e,"aaaa",2);}
        jv_control(a,voice::Divide,.5);jv_control(b,voice::Divide,1);
        jv_note_on(a,0,60,100,0,1);jv_note_on(b,0,60,100,0,1);
        double delta=0,re=0,im=0;int sample=0;
        for(int k=0;k<400;++k){jv_render(a,x);jv_render(b,y);for(int i=0;i<JV_BLOCK;++i,++sample){
            assert(std::isfinite(y[i]));if(k>100){double d=y[i]-x[i];delta+=d*d;
                double phase=6.283185307179586*523.25113*sample/JV_SAMPLE_RATE;re+=d*std::cos(phase);im+=d*std::sin(phase);}}}
        assert(delta>1e-5 && re*re+im*im>1e-4);
    }
    jv_destroy(a); jv_destroy(b);
    std::cout << "PASS: text limits, RU/DE/FR, 9 languages, 8 voices, isolation, note IDs, release, panic\n";
}
