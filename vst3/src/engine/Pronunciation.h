/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "Sc02Rom.h"

#define lexicon (jv_dictionaries()->lex)

static uint16_t lex_lookup(unsigned lang, const char *word, unsigned length)
{
    const dict_data *data = jv_dictionaries();
    size_t lo = 1, hi = data->lex_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const lex_entry *entry = &data->lex[mid];
        int cmp = (int)lang - (int)entry->language;
        if (!cmp) cmp = dict_compare(word, length, entry->word);
        if (!cmp) return (uint16_t)mid;
        if (cmp < 0) hi = mid;
        else lo = mid + 1;
    }
    return 0;
}

/* A hand-tuned entry owns the whole word, even when it only adjusts one
 * model's articulation and otherwise relies on the original letter rules. */
static const de_word *de_base_lookup(unsigned lang, uint16_t lexeme, const char *word, size_t length)
{
    if (lang != LG_DE || lexeme || !length) return NULL;
    const dict_data *data = jv_dictionaries();
    size_t lo = 0, hi = data->de_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        int cmp = dict_compare(word, length, data->de[mid].key);
        if (!cmp) return &data->de[mid];
        if (cmp < 0) hi = mid;
        else lo = mid + 1;
    }
    return NULL;
}

static int lex_route_voice(jv_lyric_route route)
{
    int panel=jv_control_values ? jv_vtrx_index(jv_control_values[JV_CTRL_VTRX]) : JV_VTRX_OFF;
    int profile=jv_route_model(route,panel);
    return profile==JV_VTRX_VT06HF ? JV_VTRX_VT06 : profile;
}

static int lex_current_voice(void)
{
    return lex_route_voice((jv_lyric_route){0});
}

static unsigned lex_transcribe(const uint8_t *phones, uint8_t *out, uint32_t *syllables)
{
    unsigned n = 0;
    *syllables = 0;
    while (n < SW_MAX && phones[n]) {
        *syllables += (phones[n] & SYB) != 0;
        out[n] = phones[n];
        ++n;
    }
    return n;
}
