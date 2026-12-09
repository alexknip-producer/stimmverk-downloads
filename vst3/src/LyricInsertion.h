/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "PhonemeLine.h"

namespace voice {
using PhonemeRowFlags=std::array<bool,lineCount>;

// Input uses UTF-8 and LF. Reserve room for the unselected text on both sides.
inline std::string boundedLyricInsertion(std::string_view before,std::string_view insert,
                                         std::string_view after,const PhonemeRowFlags& phonemes,
                                         int replacedRow=-1,bool padded=false) {
    int row=int(std::count(before.begin(),before.end(),'\n'));
    auto following=after.find_last_not_of('\n');
    auto occupied=padded ? after.substr(0,following==after.npos ? 0 : following+1) : after;
    int lastRow=lineCount-1-int(std::count(occupied.begin(),occupied.end(),'\n'));
    if(row>lastRow)return {};
    auto prefix=before.substr(before.rfind('\n')+1);
    auto suffix=after.substr(0,after.find('\n'));
    auto characters=[](std::string_view s) {
        return size_t(std::count_if(s.begin(),s.end(),[](unsigned char c){return (c&0xc0)!=0x80;}));
    };
    std::string result;
    for(;;++row) {
        auto newline=insert.find('\n');
        auto part=insert.substr(0,newline);
        bool last=newline==insert.npos || row==lastRow;
        bool phonetic=phonemes[row] && !(row==replacedRow && part.find_first_of("[]")==part.npos);
        auto used=phonetic ? prefix.size() : characters(prefix);
        if(last)used+=phonetic ? suffix.size() : characters(suffix);
        size_t limit=phonetic ? phonemeTextLimit : maxCharacters;
        for(size_t i=0;i<part.size();) {
            unsigned char c=part[i];
            size_t bytes=c<0x80 ? 1 : c<0xe0 ? 2 : c<0xf0 ? 3 : 4;
            used+=phonetic ? bytes : 1;
            if(used>limit || bytes>part.size()-i)break;
            result.append(part.substr(i,bytes));
            i+=bytes;
        }
        if(last)break;
        result+='\n';
        prefix={};
        insert.remove_prefix(newline+1);
    }
    return result;
}
}
