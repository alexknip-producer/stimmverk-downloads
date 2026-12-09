/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "TextBank.h"
#include "VoiceEngine.h"
#include <memory>

namespace voice {
constexpr size_t phonemeTextLimit=(1u<<14)-1;
struct PhonemeLine {
    int language;
    std::string generatedFrom; // empty for manually edited phonemes
    std::string display;
    Line playback;
    bool canRevertTo(const Line& source) const {
        return !generatedFrom.empty() && generatedFrom==source.original.data();
    }
};
using PhonemeRows=std::array<std::shared_ptr<const PhonemeLine>,lineCount>;
using PhonemeModels=std::array<PhonemeRows,JV_VTRX_COUNT>;

// Convert the UTF-16 source positions used for editor highlights into UTF-8
// byte positions. The source Line has already passed makeLine validation.
inline std::vector<size_t> utf8Offsets(std::string_view s) {
    std::vector<size_t> offsets;
    for(size_t i=0;i<s.size();++i) {
        auto c=static_cast<unsigned char>(s[i]);
        if((c&0xc0)==0x80)continue;
        offsets.push_back(i);
        if(c>=0xf0)offsets.push_back(i);
    }
    offsets.push_back(s.size());
    return offsets;
}

inline bool transcribeLine(const Line& line,int language,int model,bool manual,std::string& result,
                           bool stateV27=false) {
    std::string_view source(line.original.data());
    auto offsets=utf8Offsets(source);
    unsigned at=0,a,b;
    size_t previous=0;
    result.clear();
    // Literal brackets in prose are punctuation. Reserve them for generated groups.
    auto appendGap=[&](std::string_view gap) {
        for(char c:gap)if(c!='[' && c!=']')result+=c;
    };
    char group[1024];
    int status;
    int flags=(manual ? JV_PHONEMES_MANUAL : 0) | (stateV27 ? JV_PHONEMES_STATE_V27 : 0);
    while((status=jv_next_phonemes(line.sung.data(),line.languages.data(),language,model,
                                    flags,&at,&a,&b,group,sizeof group))>0) {
        auto first=offsets[line.sourceStart[a]],last=offsets[line.sourceEnd[b-1]];
        appendGap(source.substr(previous,first-previous));
        if(stateV27 && model==JV_VTRX_SV01 && (line.languages[a] ? (line.languages[a]&127) : language)==2) {
            // State v27 inferred the revert button from the generated text.
            // Its English transcription displayed only the release of CH/J.
            std::string spelling(group);
            replaceAll(spelling,"[T CH","[CH");
            replaceAll(spelling," T CH"," CH");
            replaceAll(spelling,"[D J","[J");
            replaceAll(spelling," D J"," J");
            result+=spelling;
        } else result+=group;
        previous=last;
    }
    if(status<0)return false;
    if(!result.empty())appendGap(source.substr(previous));
    return true;
}

// State versions 27 and 28 spelled SC-01 rows 05 and 06 as A1 and A2.
inline void migrateSc01VowelNames(std::string& display) {
    bool inGroup=display.find('[')==std::string::npos; // bare mnemonic row
    for(size_t i=0;i+1<display.size();++i) {
        if(display[i]=='[') inGroup=true;
        else if(display[i]==']') inGroup=false;
        else if(inGroup && (display[i]=='A' || display[i]=='a') &&
                (display[i+1]=='1' || display[i+1]=='2') &&
                (!i || std::strchr("[/ \t",display[i-1])) &&
                (i+2==display.size() || std::strchr("]/ \t",display[i+2]))) {
            display[i+1]=display[i+1]=='1' ? '2' : '1';
        }
    }
}

struct UnknownPhoneme { std::string token; int model=JV_VTRX_OFF; };

// Run punctuation, speed and language tags through the ordinary text parser.
// Each bracketed word occupies one placeholder during that pass. Expand it to
// validated phone bytes and remap editor highlights to the full display text.
inline std::shared_ptr<const PhonemeLine> compilePhonemeLine(std::string_view display,int language,int model,
                                                            std::string_view generatedFrom={},UnknownPhoneme* unknown=nullptr) {
    if(unknown)*unknown={};
    if(display.size()>phonemeTextLimit)return {};
    // A user may select the whole converted line and type a new sequence.
    // Accept bare mnemonics as one group without sending them to a dictionary.
    const std::string visible(display);
    std::string bracketed;
    bool bare=false;
    char packed[textBytes];
    auto pack=[&](std::string_view group,int groupModel) {
        jv_phoneme_range range{};
        int n=jv_pack_phonemes_checked(group.data(),unsigned(group.size()),groupModel,packed,sizeof packed,&range);
        if(!n && unknown && range.length) {
            auto token=group.substr(range.start,range.length);
            // Keep the single-line status short without cutting a UTF-8 character.
            size_t end=std::min<size_t>(token.size(),24);
            while(end && end<token.size() && (static_cast<unsigned char>(token[end])&0xc0)==0x80)--end;
            *unknown={std::string(token.substr(0,end))+(end<token.size() ? "..." : ""),groupModel};
        }
        return n;
    };
    if(display.find_first_of("[]")==std::string_view::npos &&
       display.find_first_not_of(" \t")!=std::string_view::npos) {
        bracketed="["+visible+"]";
        if(pack(bracketed,model)){
            display=bracketed;bare=true;
        }
    }
    struct Part { size_t first; std::string_view group; };
    std::vector<Part> parts;
    std::string masked;
    std::vector<unsigned> source;
    unsigned utf16=0;
    for(size_t i=0;i<display.size();) {
        if(display[i]=='[') {
            size_t end=display.find(']',i+1);
            if(end==std::string_view::npos)return {};
            parts.push_back({source.size(),display.substr(i,end-i+1)});
            masked+='-';source.push_back(utf16);utf16+=unsigned(end-i+1);i=end+1;
        } else {
            unsigned char c=display[i++];
            if(c==']')return {};
            if((c&0xc0)!=0x80) {
                source.push_back(utf16++);
                if(c>=0xf0)source.push_back(utf16++);
            }
            masked+=char(c);
        }
    }
    source.push_back(utf16);
    if(bare)
        for(auto& pos:source)pos=std::clamp(pos,1u,utf16-1)-1;
    Line compact;
    if(!makeLine(masked,language,compact))return {};
    auto row=std::make_shared<PhonemeLine>();
    row->language=language;
    row->generatedFrom=generatedFrom;
    row->display=visible;
    auto& line=row->playback;
    line.original=compact.original; // used for blank lines and trailing jump commands
    size_t part=0,out=0;
    jv_lyric_route route{};
    for(size_t i=0;compact.sung[i];++i) {
        unsigned start=compact.sourceStart[i],end=compact.sourceEnd[i];
        std::string_view bytes(&compact.sung[i],1);
        if(part<parts.size() && parts[part].first==start) {
            auto group=parts[part++].group;
            int n=pack(group,jv_route_model(route,model));
            if(!n)return {};
            bytes=std::string_view(packed,size_t(n));
        } else {
            jv_apply_route_tag(&route,(unsigned char)compact.sung[i]);
            if(compact.sung[i]>='a' && compact.sung[i]<='z')return {};
            // Keep a literal @ in a source gap as punctuation.
            if(compact.sung[i]=='@')bytes=" ";
        }
        if(out+bytes.size()>=textBytes)return {};
        for(char c:bytes) {
            line.sung[out]=c;line.languages[out]=compact.languages[i];line.speeds[out]=compact.speeds[i];
            line.sourceStart[out]=uint16_t(source[start]);line.sourceEnd[out]=uint16_t(source[end]);++out;
        }
    }
    return part==parts.size() ? row : nullptr;
}
}
