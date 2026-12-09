// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "VoiceData.h"
#include <initializer_list>

// MAME Votrax register wiring, Olivier Galibert (BSD-3-Clause).
inline uint8_t sc01Field(uint64_t word, std::initializer_list<int> bits)
{
    unsigned value = 0;
    for (int bit : bits) value = value * 2 + ((word >> bit) & 1);
    return static_cast<uint8_t>(value);
}
inline void decodeSc01(const uint8_t* data, sc01_phone (&rows)[64])
{
    for (unsigned i=0; i<512; i+=8) {
        uint64_t word = 0;
        for (unsigned j=0; j<8; ++j) word |= uint64_t(data[i+j]) << (8*j);
        rows[data[i+7] & 63] = {
            sc01Field(word,{0,7,14,21}), sc01Field(word,{2,9,16,23}), sc01Field(word,{5,12,19,26}),
            sc01Field(word,{1,8,15,22}), sc01Field(word,{6,13,20,27}), sc01Field(word,{3,10,17,24}),
            sc01Field(word,{4,11,18,25}), sc01Field(word,{34,32,30,28}), sc01Field(word,{35,33,31,29}),
            sc01Field(word,{36}), sc01Field(~word,{37,38,39,40,41,42,43})
        };
    }
}
