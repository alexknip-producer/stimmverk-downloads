/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "TransliterationTable.h"
#include "LyricLimits.h"
#include "LyricRouting.h"
#include "FrenchWords.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace voice {
inline constexpr int lineCount = 12, maxCharacters = JV_LYRIC_CHARACTERS, textBytes = JV_LYRIC_BYTES;
struct Line { std::array<char, textBytes> original{}, sung{}; std::array<uint8_t,textBytes> languages{}; std::array<uint16_t,textBytes> speeds{}, sourceStart{}, sourceEnd{}; };
struct Bank {
    std::array<Line, lineCount> lines{};
    int language = 5; // German (upstream enum)
    int selected = 0;
};
inline std::string document(const Bank& bank) {
    int last=lineCount-1;
    while(last>0 && !bank.lines[last].original[0])--last;
    std::string text;
    for(int i=0;i<=last;++i){if(i)text+='\n';text+=bank.lines[i].original.data();}
    return text;
}
// Compose the letters used by the text readers before tags or dictionaries inspect them.
inline char32_t composeLetter(char32_t base, char32_t mark) {
    std::u32string_view letters, composed;
    switch (mark) {
    case 0x300: letters=U"aeiouAEIOU"; composed=U"àèìòùÀÈÌÒÙ"; break;
    case 0x301: letters=U"aeiouAEIOU"; composed=U"áéíóúÁÉÍÓÚ"; break;
    case 0x302: letters=U"aeiouAEIOU"; composed=U"âêîôûÂÊÎÔÛ"; break;
    case 0x303: letters=U"anoANO"; composed=U"ãñõÃÑÕ"; break;
    case 0x306: letters=U"иИ"; composed=U"йЙ"; break;
    case 0x308: letters=U"aeiouyAEIOUYеЕ"; composed=U"äëïöüÿÄËÏÖÜŸёЁ"; break;
    case 0x327: letters=U"cC"; composed=U"çÇ"; break;
    default: return 0;
    }
    auto i=letters.find(base);
    return i==letters.npos ? 0 : composed[i];
}

// Offsets refer to UTF-16 positions in the original, possibly decomposed text.
inline bool decode(std::string_view s, std::u32string& out,
                   std::array<uint16_t,maxCharacters+1>& offsets) {
    unsigned characters=0;
    uint16_t utf16=0;
    out.clear();
    for (size_t i = 0; i < s.size();) {
        uint32_t c = static_cast<unsigned char>(s[i++]);
        int n = 0;
        if (c >= 0xF0 && c <= 0xF4) { n = 3; c &= 7; }
        else if (c >= 0xE0 && c <= 0xEF) { n = 2; c &= 15; }
        else if (c >= 0xC2 && c <= 0xDF) { n = 1; c &= 31; }
        else if (c >= 128) return false;
        if (i + n > s.size()) return false;
        for (int j = 0; j < n; ++j) {
            auto b = static_cast<unsigned char>(s[i++]);
            if ((b & 0xC0) != 0x80) return false;
            c = (c << 6) | (b & 63);
        }
        if ((n == 1 && c < 0x80) || (n == 2 && c < 0x800) ||
            (n == 3 && c < 0x10000) || c > 0x10FFFF ||
            (c >= 0xD800 && c <= 0xDFFF) || c == 0 || c == '\r' || c == '\n') return false;
        if (++characters > maxCharacters) return false;
        char32_t composed = c >= 0x300 && c <= 0x36f && !out.empty() ? composeLetter(out.back(),c) : 0;
        if (composed) out.back()=composed;
        else {
            offsets[out.size()]=utf16;
            out.push_back(static_cast<char32_t>(c));
        }
        utf16+=c>0xffff ? 2 : 1;
    }
    offsets[out.size()]=utf16;
    return true;
}
inline void replaceAll(std::string& s, const std::string& from, const std::string& to) {
    size_t p = 0;
    while ((p = s.find(from, p)) != std::string::npos) { s.replace(p, from.size(), to); p += to.size(); }
}
inline bool makeLine(std::string_view utf8, int language, Line& line) {
    std::u32string chars;
    std::array<uint16_t,maxCharacters+1> offsets;
    if (language < 1 || language > 9 || utf8.size() >= textBytes || !decode(utf8, chars, offsets)) return false;
    std::string latin;
    auto append = [&](char32_t c) {
        { // Transliteration is independent of the selected pronunciation language.
            if (c >= U'А' && c <= U'Я') c += 32;
            if (c == U'Ё') c = U'ё';
            if (language == 4 && c == U'ь') { latin += "'"; return; }
            if (language == 4 && c == U'ъ') { latin += "''"; return; }
            // RU needs a distinct vowel token; other languages keep their old transliteration.
            if (language == 4 && c == U'э') { latin += "eh"; return; }
            if (c == U'ё') { latin += russianLatin[6]; return; }
            if (c >= U'а' && c <= U'я') {
                int i = int(c - U'а'); if (c >= U'ж') ++i;
                latin += russianLatin[i]; return;
            }
        }
        if (c >= U'A' && c <= U'Z') c += 32;
        if (c >= U'À' && c <= U'Þ' && c != U'×') c += 32;
        if (c == U'ẞ') c = U'ß';
        if (c == U'’' || c == U'‘') c = U'\'';
        if (c == U'ñ') { latin += "ny"; return; }
        if (c == U'ç') { latin += 's'; return; }
        if (language == 5) {
            if (c == U'ä') { latin += "ae"; return; }
            if (c == U'ö') { latin += "oe"; return; }
            if (c == U'ü') { latin += "ue"; return; }
            if (c == U'ß') { latin += "ss"; return; }
        }
        if (language == 6) {
            if (c == U'é') { latin += "ei"; return; }
            if (c == U'è' || c == U'ê') { latin += "eh"; return; }
            if (c == U'œ' || c == U'Œ') { latin += "oe"; return; }
        }
        if (language == 7 && (c == U'ü' || (c >= U'ǖ' && c <= U'ǜ'))) { latin += 'v'; return; }
        if ((language == 8 || language == 9) && (c == U'ã' || c == U'õ' || c == U'ñ')) {
            latin += c == U'ã' ? "a~" : c == U'õ' ? "o~" : "n~"; return;
        }
        if (c == U'á' || c == U'à' || c == U'â' || c == U'ä' || c == U'ã' || c == U'å') c = 'a';
        if (c == U'é' || c == U'è' || c == U'ê' || c == U'ë') c = 'e';
        if (c == U'í' || c == U'ì' || c == U'î' || c == U'ï') c = 'i';
        if (c == U'ó' || c == U'ò' || c == U'ô' || c == U'ö' || c == U'õ') c = 'o';
        if (c == U'ú' || c == U'ù' || c == U'û' || c == U'ü') c = 'u';
        if (c >= 0x300 && c <= 0x36F) return;
        if (c == U'—' || c == U'–') { latin += '\v'; return; }
        if (c == U'¡' || c == U'¿') return;
        if (c > 126) { latin+=' ';return; } // retain original Unicode; skip unsupported phonetics
        latin += c < 32 ? ' ' : char(c);
    };
    std::vector<std::pair<uint16_t,uint16_t>> source;
    std::vector<uint8_t> byteLanguages;
    std::vector<uint16_t> byteSpeeds;
    bool pendingMarker=false;
    auto codeLanguage=[](char32_t a,char32_t b){
        if(a>=U'A' && a<=U'Z')a+=32;if(b>=U'A' && b<=U'Z')b+=32;
        if(a=='j' && b=='p')return 3; // #JA is the original tag.
        constexpr const char* codes[]={"es","en","ja","ru","de","fr","zh","pt","gn"};
        for(int i=0;i<9;++i)if(a==codes[i][0] && b==codes[i][1])return i+1;
        return 0;
    };
    auto letter=[](char32_t c){return (c>=U'a' && c<=U'z') || (c>=U'A' && c<=U'Z');};
    uint16_t currentSpeed=0;
    for(size_t i=0;i<chars.size();++i){char32_t c=chars[i];
        const uint16_t start=offsets[i];
        if(c==U'#' && (i==0 || chars[i-1]!=U'#')) {
            size_t end=i+1;
            while(end<chars.size() && jv_route_identifier(chars[end]))++end;
            char name[6]; // VT06HF is the longest model name.
            const size_t length=end-i-1;
            if(length && length<=sizeof name) {
                for(size_t j=0;j<length;++j)name[j]=char(chars[i+1+j]);
                if(unsigned tag=jv_named_route_tag(name,length)) {
                    latin+=char(tag);
                    source.emplace_back(start,offsets[end]);
                    byteLanguages.push_back(uint8_t(language));
                    byteSpeeds.push_back(currentSpeed);
                    i=end-1;continue;
                }
            }
        }
        if(c==U'#' && (i==0 || chars[i-1]!=U'#') && i+2<chars.size() && (chars[i+1]==U's' || chars[i+1]==U'S') && (chars[i+2]==U'r' || chars[i+2]==U'R')){
            size_t end=i+3;unsigned speed=0;bool valid=false;
            if(end<chars.size() && chars[end]>=U'0' && chars[end]<=U'9'){
                size_t digits=end;while(end<chars.size() && chars[end]>=U'0' && chars[end]<=U'9' && speed<=JV_LYRIC_RATE_MAX){speed=speed*10+unsigned(chars[end]-U'0');++end;}
                valid=end>digits && speed>=10 && speed<=JV_LYRIC_RATE_MAX && (end==chars.size() || (!letter(chars[end]) && !(chars[end]>=U'0' && chars[end]<=U'9')));
            }
            else if(end==chars.size() || (chars[end]!=U'=' && !letter(chars[end])))valid=true;
            if(valid){currentSpeed=(uint16_t)speed;i=end-1;continue;}
        }
        if(c==U'#' && i+2<chars.size() && (i+3==chars.size() || !letter(chars[i+3]))) {
            int selected=codeLanguage(chars[i+1],chars[i+2]);
            if(selected){language=selected;pendingMarker=true;i+=2;continue;}
        }
        if (language==LG_FR && frenchLetter(c) &&
            (!i || pendingMarker || (!frenchLetter(chars[i-1]) && chars[i-1]!=U'_' && chars[i-1]!=U'~' &&
             !(chars[i-1]>=0x300 && chars[i-1]<=0x36f))) && jv_dictionaries()->fr_count) {
            auto match=frenchMatch(chars,i);
            if (match.index>=0) {
                char token[JV_FR_WORD_BYTES];
                jv_fr_encode(token,(unsigned)match.index,match.onset);
                latin.append(token,sizeof token);
                source.insert(source.end(),JV_FR_WORD_BYTES,{start,offsets[match.end]});
                byteSpeeds.insert(byteSpeeds.end(),JV_FR_WORD_BYTES,currentSpeed);
                byteLanguages.insert(byteLanguages.end(),JV_FR_WORD_BYTES,LG_FR);
                if (pendingMarker) { byteLanguages[byteLanguages.size()-JV_FR_WORD_BYTES]|=0x80; pendingMarker=false; }
                i=match.end-1;continue;
            }
        }
        size_t before=latin.size();
        // Preserve exact German phoneme escapes until the phoneme reader sees them.
        bool escape=language==5 && i+1<chars.size() &&
            ((c==U'r' && chars[i+1]==U'R') || (c==U'z' && chars[i+1]==U'Z'));
        if(escape){latin+=c==U'r' ? "rR":"zZ";++i;}else append(c);
        source.insert(source.end(),latin.size()-before,{start,offsets[i+1]});
        byteLanguages.insert(byteLanguages.end(),latin.size()-before,(uint8_t)language);
        byteSpeeds.insert(byteSpeeds.end(),latin.size()-before,currentSpeed);
        if(pendingMarker && before<latin.size() && ((latin[before]>='a' && latin[before]<='z') || latin[before]=='\'' || latin[before]=='-' || latin[before]=='@')){
            byteLanguages[before]|=0x80;pendingMarker=false;}
    }
    {
        auto vowel = [](char c) { return std::string_view("aeiouy").find(c) != std::string_view::npos; };
        for (size_t i = 0; i < latin.size(); ++i) {
            if ((unsigned char)latin[i]==JV_FR_WORD) { i+=JV_FR_WORD_BYTES-1;continue; }
            for (auto pair : {std::pair{"ain", "e~"}, {"an", "a~"}, {"en", "a~"}, {"on", "o~"}, {"in", "e~"}}) {
                size_t n = std::strlen(pair.first);
                bool french=i+n<=latin.size();for(size_t j=0;french && j<n;++j)french=(byteLanguages[i+j]&0x7f)==6;
                if (french && latin.compare(i,n,pair.first) == 0 && (i+n == latin.size() || (byteLanguages[i+n]&0x7f)!=6 || !vowel(latin[i+n]))) {
                    auto span=std::make_pair(source[i].first,source[i+n-1].second);
                    source.erase(source.begin()+i,source.begin()+i+n);
                    source.insert(source.begin()+i,std::strlen(pair.second),span);
                    uint8_t marker=byteLanguages[i]&0x80;
                    byteLanguages.erase(byteLanguages.begin()+i,byteLanguages.begin()+i+n);
                    byteLanguages.insert(byteLanguages.begin()+i,std::strlen(pair.second),6);
                    byteLanguages[i]|=marker;
                    uint16_t speed=byteSpeeds[i];byteSpeeds.erase(byteSpeeds.begin()+i,byteSpeeds.begin()+i+n);
                    byteSpeeds.insert(byteSpeeds.begin()+i,std::strlen(pair.second),speed);
                    latin.replace(i,n,pair.second); ++i; break;
                }
            }
        }
    }
    if (latin.size() >= textBytes) return false;
    line = {};
    std::memcpy(line.original.data(), utf8.data(), utf8.size());
    std::memcpy(line.sung.data(), latin.data(), latin.size());
    for(size_t i=0;i<source.size();++i){line.sourceStart[i]=source[i].first;line.sourceEnd[i]=source[i].second;line.languages[i]=byteLanguages[i];line.speeds[i]=byteSpeeds[i];}
    return true;
}
}
