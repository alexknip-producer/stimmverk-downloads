/* SPDX-License-Identifier: GPL-3.0-only
 * Compact transliteration readers. These are deliberately phonetic singing
 * approximations using VOICE's existing phonemes, not speech dictionaries.
 * Mandarin takes pinyin (notes determine pitch, not lexical tones). */
#include "GermanReader.h"

#define LR (1u<<(LG_RU-LG_RU))
#define LZ (1u<<(LG_ZH-LG_RU))
#define LP (1u<<(LG_PT-LG_RU))
#define LG (1u<<(LG_GN-LG_RU))
typedef struct { char s[5]; uint8_t langs,a,b; } sy_rule_t;
static const sy_rule_t SY_RULES[] = {
    {"shch",LR,PH_SH,0},
    {"zh",LR|LZ|LP|LG,PH_ZH,0}, {"kh",LR,PH_X,0}, {"sh",LR|LZ,PH_SH,0},
    {"ch",LR|LZ,PH_CH,0}, {"ch",LP|LG,PH_SH,0},
    {"ts",LR,PH_TS,0}, {"yu",LR,PH_Y,PH_U}, {"ya",LR,PH_Y,PH_A},
    {"yo",LR,PH_Y,PH_O}, {"ye",LR,PH_Y,PH_E},
    {"nh",LP,PH_NY,0}, {"lh",LP,PH_Y,0},
    {"ny",LG,PH_NY,0}, {"ng",LZ|LG,PH_NG,0},
    {"a~",LP|LG,PH_A,PH_NM}, {"e~",LP|LG,PH_E,PH_NM},
    {"i~",LP|LG,PH_I,PH_NM}, {"o~",LP|LG,PH_O,PH_NM},
    {"u~",LP|LG,PH_U,PH_NM}, {"y~",LG,PH_UH,PH_NM},
    {"j",LP|LG,PH_ZH,0},
    {"x",LP|LZ,PH_SH,0}, {"q",LZ,PH_CH,0}, {"j",LZ,PH_J,0},
    {"c",LZ,PH_TS,0}, {"z",LZ,PH_TS,0}, {"r",LZ,PH_RA,0},
    {"v",LZ,PH_UJ,0}, {"eh",LR,PH_EH,0}, {"ya",LR,PH_AE,0}, {"a",LR,PH_A,0}, {"e",LR,PH_E,0}, {"i",LR,PH_I,0}, {"y",LR,PH_UH,0}, {"o",LR,PH_O,0}, {"u",LR,PH_U,0}, {"y",LG,PH_UH,0},
    {"h",LR|LZ|LP|LG,PH_H,0}, {"v",LR|LP,PH_V,0},
    {"g",LR|LZ|LG,PH_G,0}, {"j",LR,PH_Y,0}, {"z",LR|LP,PH_Z,0},
    {"'",LG,PH_H,0}
};
static spelling_sound default_spelling(unsigned lang, char letter, char next)
{
    static const uint8_t alphabet[] = {
        PH_A, PH_B, PH_K, PH_D, PH_E, PH_F, PH_G, 0, PH_I, PH_X, PH_K, PH_L, PH_M,
        PH_N, PH_O, PH_P, PH_K, PH_RT, PH_S, PH_T, PH_U, PH_V, PH_W, PH_S, PH_Y, PH_Z
    };
    spelling_sound sound = {0};
    if (letter >= 'a' && letter <= 'z') sound.first = alphabet[letter-'a'];
    if ((lang == LG_FR || lang == LG_PT) && (next == 'e' || next == 'i')) {
        if (letter == 'c') sound.first = PH_S;
        if (letter == 'g') sound.first = PH_ZH;
    }
    return sound;
}

#include "FrenchReader.h"

static unsigned sy_ext(unsigned lang, const char *word, unsigned length,
                       uint8_t *phones, uint8_t *kinds)
{
    if (lang == LG_DE) return german_tokens(word, length, phones, kinds);
    if (lang == LG_FR) return french_tokens(word, length, phones, kinds);
    unsigned count = 0;
    unsigned mask = 1u << (lang - LG_RU);
    for (unsigned at = 0; at < length && count + 2 <= SW_MAX;) {
        char letter = word[at];
        char next = at + 1 < length ? word[at+1] : 0;
        spelling_sound sound = default_spelling(lang, letter, next);
        unsigned consumed = 1;
        for (unsigned i = 0; i < NELEM(SY_RULES); ++i) {
            const sy_rule_t *rule = &SY_RULES[i];
            if (!(rule->langs & mask) || rule->s[0] != letter) continue;
            size_t n = strlen(rule->s);
            if (n > length - at || memcmp(word + at, rule->s, n)) continue;
            sound = (spelling_sound){rule->a, rule->b};
            consumed = (unsigned)n;
            break;
        }
        count = append_spelling(sound, sound.first == PH_I || sound.first == PH_U,
                                count, phones, kinds);
        at += consumed;
    }
    return count;
}
#undef LR
#undef LZ
#undef LP
#undef LG
