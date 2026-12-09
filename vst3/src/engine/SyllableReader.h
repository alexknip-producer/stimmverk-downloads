/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

enum { TK_C, TK_S, TK_W }; /* consonant, strong vowel, weak vowel */

static uint8_t spelling_vowel(int c)
{
    switch (c) {
    case 'a': return PH_A;
    case 'e': return PH_E;
    case 'i': return PH_I;
    case 'o': return PH_O;
    case 'u': return PH_U;
    default: return PH_SIL;
    }
}

static int sy_isv(int c) { return spelling_vowel(c) != PH_SIL; }

static uint32_t sy_es_tok(const char *word, uint32_t length, uint8_t *phones, uint8_t *kinds)
{
    static const uint8_t letters[26] = {
        PH_A, PH_B, PH_K, PH_D, PH_E, PH_F, PH_G, 0, PH_I, PH_X, PH_K, PH_L, PH_M,
        PH_N, PH_O, PH_P, PH_K, PH_RT, PH_S, PH_T, PH_U, PH_B, PH_W, PH_S, PH_I, PH_S
    };
    unsigned count = 0;
    for (unsigned at = 0; at < length && count + 2 <= SW_MAX; ++at) {
        int letter = word[at];
        if (letter < 'a' || letter > 'z') continue;
        int next = at + 1 < length ? word[at+1] : 0;
        int after = at + 2 < length ? word[at+2] : 0;
        unsigned phone = letters[letter-'a'];
        if (letter == 'g' && next == 'u' && (after == 'i' || after == 'e')) ++at;
        else if (letter == 'q' && next == 'u') ++at;
        else if (letter == 'n' && next == 'y' && sy_isv(after)) { phone = PH_NY; ++at; }
        else if (letter == 'c' && next == 'h') { phone = PH_CH; ++at; }
        else if (letter == 'z' && next == 'h') { phone = PH_ZH; ++at; }
        else if (letter == 'l' && next == 'l') { phone = PH_Y; ++at; }
        else if (letter == 'r' && next == 'r') { phone = PH_RR; ++at; }
        else if (letter == 'r' && (!count || phones[count-1] == PH_N ||
                                   phones[count-1] == PH_L || phones[count-1] == PH_S)) phone = PH_RR;
        else if (letter == 'c' && (next == 'e' || next == 'i')) phone = PH_S;
        else if (letter == 'g' && (next == 'e' || next == 'i')) phone = PH_X;
        else if (letter == 'y' && sy_isv(next)) phone = PH_Y;
        else if (letter == 'x') { phones[count] = PH_K; kinds[count++] = TK_C; }
        if (!phone) continue;
        phones[count] = (uint8_t)phone;
        kinds[count++] = phone == PH_I || phone == PH_U ? TK_W : ph_vowel(phone) ? TK_S : TK_C;
    }
    return count;
}

static int onset_pair(unsigned first, unsigned second)
{
    if (second != PH_RT && second != PH_L) return 0;
    switch (first) {
    case PH_D: return second == PH_RT;
    case PH_P: case PH_B: case PH_F: case PH_K: case PH_G: case PH_T: return 1;
    default: return 0;
    }
}

static uint32_t sy_syl(const uint8_t *phones, const uint8_t *kinds, unsigned count,
                       uint8_t *out, uint32_t *syllables)
{
    memcpy(out, phones, count);
    *syllables = 0;
    unsigned previous_end = 0;
    for (unsigned i = 0; i < count;) {
        if (kinds[i] == TK_C) { ++i; continue; }
        unsigned begin = i++;
        unsigned nucleus = begin;
        while (i < count && kinds[i] != TK_C && !(kinds[i-1] == TK_S && kinds[i] == TK_S)) {
            if (kinds[nucleus] == TK_W) nucleus = i;
            ++i;
        }
        unsigned onset = 0;
        if (*syllables) {
            onset = begin;
            if (begin > previous_end) --onset;
            if (onset > previous_end && onset_pair(phones[onset-1], phones[onset])) --onset;
        }
        for (unsigned j = begin; j < nucleus; ++j) out[j] = phones[j] == PH_I ? PH_Y : PH_W;
        out[onset] |= SYB;
        ++*syllables;
        previous_end = i;
    }
    return *syllables ? count : 0;
}

static unsigned japanese_onset(char letter, char next, unsigned vowel)
{
    static const uint8_t letters[26] = {
        0, PH_B, PH_K, PH_D, 0, PH_F, PH_G, PH_H, 0, PH_J, PH_K, PH_RT, PH_M,
        PH_N, 0, PH_P, PH_K, PH_RT, PH_S, PH_T, 0, PH_V, PH_W, PH_K, PH_Y, PH_Z
    };
    unsigned phone = letters[letter-'a'];
    if (next == 'h') {
        if (letter == 's') return PH_SH;
        if (letter == 'c') return PH_CH;
        if (letter == 'z') return PH_ZH;
    }
    if (letter == 't' && next == 's') return PH_TS;
    if (vowel == PH_I) {
        if (phone == PH_S) return PH_SH;
        if (phone == PH_T) return PH_CH;
        if (phone == PH_Z || phone == PH_D) return PH_J;
    }
    if (vowel == PH_U) {
        if (phone == PH_T) return PH_TS;
        if (phone == PH_H) return PH_F;
        if (phone == PH_D) return PH_Z;
    }
    return phone;
}

/* Every mora begins with a flagged phone. The count also covers morae beyond
 * the output capacity, as expected by the pronunciation reader. */
static uint32_t sy_ja(const char *word, uint32_t length, uint8_t *out, uint32_t *morae)
{
    unsigned count = 0, previous_vowel = PH_A;
    int doubled = 0;
    *morae = 0;
    for (unsigned at = 0; at < length;) {
        char c = word[at++];
        char next = at < length ? word[at] : 0;
        unsigned vowel = spelling_vowel(c);
        uint8_t mora[4];
        unsigned size = 0;
        if (c == '-') mora[size++] = (uint8_t)previous_vowel;
        else if (c == 'n' && !sy_isv(next) && next != 'y') {
            mora[size++] = PH_NM;
            if ((next == 'n' || next == '\'') && (at+1 == length || !sy_isv(word[at+1]))) ++at;
        } else if (!vowel && c >= 'a' && c <= 'z' && (c == next || (c == 't' && next == 'c'))) {
            doubled = 1;
            continue;
        } else if (c >= 'a' && c <= 'z') {
            if (doubled) mora[size++] = PH_SIL;
            doubled = 0;
            if (vowel) {
                if (vowel == PH_U && *morae && previous_vowel == PH_O) vowel = PH_O;
            } else {
                int palatal = 0;
                while (at < length && word[at] != '-' && !sy_isv(word[at])) {
                    if (word[at++] == 'y') palatal = 1;
                }
                if (at < length && word[at] != '-') vowel = spelling_vowel(word[at++]);
                unsigned onset = japanese_onset(c, next, vowel);
                if (onset != PH_W || vowel != PH_O) mora[size++] = (uint8_t)onset;
                if (palatal && onset != PH_SH && onset != PH_CH && onset != PH_J) mora[size++] = PH_Y;
            }
            previous_vowel = !vowel || vowel == PH_U ? PH_UJ : vowel;
            mora[size++] = (uint8_t)previous_vowel;
        } else continue;
        mora[0] |= SYB;
        unsigned room = SW_MAX - count;
        unsigned written = size < room ? size : room;
        memcpy(out + count, mora, written);
        count += written;
        ++*morae;
    }
    return count;
}

typedef struct {
    uint8_t first, second;
} spelling_sound;

/* By convention a vowel after the first sound of a spelling is an offglide. */
static unsigned append_spelling(spelling_sound sound, int weak_first, unsigned at,
                                uint8_t *phones, uint8_t *kinds)
{
    if (sound.first && at < SW_MAX) {
        phones[at] = sound.first;
        kinds[at++] = ph_vowel(sound.first) ? (weak_first ? TK_W : TK_S) : TK_C;
    }
    if (sound.second && at < SW_MAX) {
        phones[at] = sound.second;
        kinds[at++] = ph_vowel(sound.second) ? TK_W : TK_C;
    }
    return at;
}

static unsigned sy_en_rules(const char *word, unsigned length, uint8_t *phones, uint8_t *kinds)
{
    static const uint8_t single[] = {
        PH_AE, PH_B, PH_K, PH_D, PH_EH, PH_F, PH_G, PH_H, PH_IH, PH_J, PH_K, PH_L, PH_M,
        PH_N, PH_AA, PH_P, 0, PH_RA, PH_S, PH_T, PH_AH, PH_V, PH_W, PH_K, PH_IH, PH_Z
    };
    static const struct { char pair[3]; spelling_sound sound; } pairs[] = {
        {"zh", {PH_ZH}}, {"sh", {PH_SH}}, {"ch", {PH_CH}}, {"th", {PH_TH}},
        {"ph", {PH_F}}, {"wh", {PH_W}}, {"ck", {PH_K}}, {"qu", {PH_K, PH_W}},
        {"gh", {0}}, {"ee", {PH_I}}, {"ea", {PH_I}}, {"oo", {PH_U}},
        {"ou", {PH_AA, PH_UH}}, {"ow", {PH_AA, PH_UH}}, {"ai", {PH_E, PH_IH}},
        {"ay", {PH_E, PH_IH}}, {"oa", {PH_O, PH_UH}}, {"oi", {PH_AO, PH_IH}},
        {"oy", {PH_AO, PH_IH}}, {"au", {PH_AO}}, {"aw", {PH_AO}}
    };
    unsigned long_vowel = length;
    if (length >= 3 && word[length-1] == 'e' && !sy_isv(word[length-2]) && sy_isv(word[length-3]))
        long_vowel = length - 3;
    unsigned count = 0;
    for (unsigned at = 0; at < length && count < SW_MAX;) {
        unsigned start = at++;
        char c = word[start], next = at < length ? word[at] : 0;
        if (c < 'a' || c > 'z') continue;
        if (c == 'e' && at == length && length > 2) break;
        spelling_sound sound = {single[c-'a'], 0};
        if (start == long_vowel) {
            switch (c) {
            case 'a': sound = (spelling_sound){PH_E, PH_IH}; break;
            case 'i': sound = (spelling_sound){PH_AA, PH_IH}; break;
            case 'o': sound = (spelling_sound){PH_O, PH_UH}; break;
            case 'u': sound.first = PH_U; break;
            default: sound.first = PH_I; break;
            }
        } else if (c == 'y') {
            if (!start || sy_isv(next)) sound.first = PH_Y;
            else if (at == length) sound.first = PH_I;
        } else if (c == 'i' && next == 'g' && at + 1 < length && word[at+1] == 'h') {
            sound = (spelling_sound){PH_AA, PH_IH};
            at += 2;
        } else {
            if ((c == 'k' && !start && next == 'n') || (c == 'w' && next == 'r') ||
                (c == 'l' && next == 'l') || (c == 'h' && !sy_isv(next))) continue;
            if (c == 'x') sound.second = PH_S;
            if (c == 'c' && (next == 'e' || next == 'i' || next == 'y')) sound.first = PH_S;
            if (c == 's' && start && sy_isv(word[start-1]) && sy_isv(next)) sound.first = PH_Z;
            if (c == 'n' && next == 'g' && (at+1 == length || !sy_isv(word[at+1]))) {
                sound.first = PH_NG;
                ++at;
            } else {
                for (unsigned i = 0; i < NELEM(pairs); ++i) {
                    if (pairs[i].pair[0] != c || pairs[i].pair[1] != next) continue;
                    sound = pairs[i].sound;
                    ++at;
                    break;
                }
            }
        }
        count = append_spelling(sound, 0, count, phones, kinds);
    }
    return count;
}
