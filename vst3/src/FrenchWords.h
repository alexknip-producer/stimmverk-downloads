/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "DictionaryData.h"
#include <string>
#include <string_view>

namespace voice {
// French words enter the engine after dictionary lookup on their written form.
// Save states retain the Unicode source and rebuild these transient references.
inline char32_t frenchLower(char32_t c)
{
    if (c >= U'A' && c <= U'Z') return c + 32;
    if (c >= U'À' && c <= U'Þ' && c != U'×') return c + 32;
    if (c == U'Ÿ') return U'ÿ';
    return c == U'Œ' ? U'œ' : c;
}
inline bool frenchLetter(char32_t c)
{
    c = frenchLower(c);
    return (c >= U'a' && c <= U'z') || std::u32string_view(U"àâäæçéèêëîïôöœùûüÿ").find(c) != std::u32string_view::npos;
}
inline void frenchAppend(std::string& key, char32_t c)
{
    c = frenchLower(c);
    if (c <= 127) key += static_cast<char>(c);
    else {
        key += static_cast<char>(0xc0 | (c >> 6));
        key += static_cast<char>(0x80 | (c & 63));
    }
}
struct FrenchMatch { size_t end; int index; char onset; };

inline FrenchMatch frenchMatch(std::u32string_view text, size_t start)
{
    FrenchMatch match{start, -1, 'a'}; // 'a' denotes an empty onset
    size_t pos = start;
    std::string key;
    while (pos < text.size()) {
        while (pos < text.size() && frenchLetter(text[pos]))
            frenchAppend(key,text[pos++]);
        if (pos < text.size() && (text[pos] == U'\'' || text[pos] == U'’' || text[pos] == U'‘') &&
            match.onset == 'a' && (key == "qu" || (key.size()==1 && std::string_view("cdjlmnst").find(key[0])!=std::string_view::npos)) &&
            pos+1 < text.size() && frenchLetter(text[pos+1])) {
            match.onset = key.front();
            key.clear();
            ++pos;
            continue;
        }
        if (pos<text.size() && (text[pos]==U'~' || text[pos]==U'_' ||
            (text[pos]>=0x300 && text[pos]<=0x36f))) break;
        int compound=0;
        int index = jv_fr_find(key.data(),key.size(),&compound);
        if (index >= 0) { match.index = index; match.end = pos; }
        // A space can separate parts of a written number (e.g. vingt et un).
        // Continue only if a longer compound with this prefix exists.
        if (!compound || pos+1 >= text.size() || (text[pos]!=U'-' && text[pos]!=U' ') ||
            !frenchLetter(text[pos+1])) break;
        key += '-';
        ++pos;
    }
    return match;
}
}
