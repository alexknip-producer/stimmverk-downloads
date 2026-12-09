/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "VoiceControlIds.h"

enum { JV_WORD_MAX_PHONES = 32 };
/* FC, onset letter, four a..p nibbles; no NUL or routing bytes in the payload. */
enum { JV_FR_WORD = 0xfc, JV_FR_WORD_BYTES = 6 };
static inline void jv_fr_encode(char *dst, unsigned index, char onset)
{
    dst[0]=(char)JV_FR_WORD;
    dst[1]=onset;
    for (int i=JV_FR_WORD_BYTES-1;i>=2;--i) {
        dst[i]=(char)('a'+(index&15));
        index>>=4;
    }
}
#define SYB 0x40u /* first phoneme of a syllable */
enum { LG_OFF, LG_ES, LG_EN, LG_JA, LG_RU, LG_DE, LG_FR, LG_ZH, LG_PT, LG_GN, LG_N };

/* Indexed by the current syllable. Zero means use the renderer's usual value. */
typedef struct {
    uint8_t nucleus_code, onset_code, preceding_code;
    uint8_t short_aspirate, aspiration_ms, onset_phase;
    uint8_t hold_second_vowel;
    uint8_t tract_art_divisor;  /* SSI-263 clock divisor, 8 - ART */
} lex_syllable;

typedef struct {
    uint8_t phones[JV_WORD_MAX_PHONES];
    uint8_t target_phone, target_profile;
    uint8_t noise_phone, dental_ms;
    uint8_t coda_air_phone, coda_air_ms, final_ich, long_e;
    uint16_t noise_limit_hz;
    uint8_t syllables;
    lex_syllable syllable[8];
    /* VS-6 targets are four-bit codes. Optional glide_ms sets
     * the travel time of the moving poles into an offglide at neutral Glide. */
    struct { uint8_t phone, f1, f2, f3, glide_ms; } vs6_locus;
} lex_layer;

typedef struct {
    const char *word;
    unsigned language;
    lex_layer common;
    lex_layer voice[JV_VTRX_COUNT];
} lex_entry;

typedef struct {
    const char *key, *reading;
    uint8_t stress, vowels;
} ru_word;

typedef struct {
    const char *key;
    uint8_t phones[JV_WORD_MAX_PHONES], count;
} pronunciation_word;

typedef struct {
    const char *key;
    uint8_t phones[JV_WORD_MAX_PHONES], stress;
    uint32_t ich_mask, long_vowel_mask;
} de_word;

/* Immutable for the lifetime of the module. Index zero is the empty lexeme. */
typedef struct {
    const lex_entry *lex;
    size_t lex_count;
    const ru_word *ru;
    size_t ru_count;
    const pronunciation_word *cmu;
    size_t cmu_count;
    const de_word *de;
    size_t de_count;
    const pronunciation_word *fr;
    size_t fr_count;
} dict_data;

#ifdef __cplusplus
extern "C" {
#endif
const dict_data *jv_dictionaries(void);
/* Returns an index into the immutable module-local table, or -1. */
int jv_fr_find(const char *key, size_t length, int *compound);
#ifdef __cplusplus
}
#endif
