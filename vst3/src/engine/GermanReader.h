/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

/* Decode the normalized editor spelling, including its rR and zZ overrides.
 * Each step reserves room for a two-phone diphthong at the word limit. */
static unsigned german_tokens(const char *word, unsigned length, uint8_t *phones, uint8_t *kinds)
{
    static const uint8_t single[] = {
        PH_A, PH_B, PH_K, PH_D, PH_E, PH_F, PH_G, PH_H, PH_I, PH_Y, PH_K, PH_L, PH_M,
        PH_N, PH_O, PH_P, PH_K, PH_RT, PH_S, PH_T, PH_U, PH_F, PH_V, PH_S, PH_Y, PH_TS
    };
    unsigned count = 0;
    for (unsigned at = 0; at < length && count + 2 <= SW_MAX;) {
        unsigned start = at;
        unsigned c = (unsigned char)word[at++];
        if (c < 'a' || c > 'z') continue;
        unsigned next = at < length ? (unsigned char)word[at] : 0;
        spelling_sound sound = {single[c - 'a'], 0};

#define DE_PAIR(a,b) (((a) << 8) | (b))
        switch (DE_PAIR(c, next)) {
        case DE_PAIR('s','t'):
            /* Leave t for the next spelling, which can itself be ts. */
            if (start == 0) sound.first = PH_SH;
            break;
        case DE_PAIR('s','c'):
            if (length - at >= 2 && word[at+1] == 'h') {
                sound.first = PH_SH;
                at += 2;
            }
            break;
        case DE_PAIR('c','h'): sound.first = PH_X;  ++at; break;
        case DE_PAIR('z','h'): sound.first = PH_ZH; ++at; break;
        case DE_PAIR('t','s'): sound.first = PH_TS; ++at; break;
        case DE_PAIR('r','r'): sound.first = PH_RT; ++at; break;
        case DE_PAIR('r','R'): sound.first = PH_RR; ++at; break;
        case DE_PAIR('z','Z'): sound.first = PH_Z;  ++at; break;
        case DE_PAIR('a','e'): sound.first = PH_EH; ++at; break;
        case DE_PAIR('o','e'): sound.first = PH_ER; ++at; break;
        case DE_PAIR('u','e'): sound.first = PH_UJ; ++at; break;
        case DE_PAIR('i','e'): sound.first = PH_I;  ++at; break;
        case DE_PAIR('e','i'): sound = (spelling_sound){PH_A, PH_I}; ++at; break;
        case DE_PAIR('e','u'): sound = (spelling_sound){PH_O, PH_I}; ++at; break;
        }
#undef DE_PAIR
        count = append_spelling(sound, sound.first == PH_I || sound.first == PH_U,
                                count, phones, kinds);
    }
    return count;
}
