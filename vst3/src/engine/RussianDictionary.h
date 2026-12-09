/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

/* The text readers supply a normalized byte range, including for inline #RU. */
static const ru_word *ru_lookup(const char *word, unsigned length)
{
    const dict_data *data = jv_dictionaries();
    size_t lo=0, hi=data->ru_count;
    while (lo<hi) {
        size_t mid=lo+(hi-lo)/2;
        int cmp=dict_compare(word,length,data->ru[mid].key);
        if (!cmp) return &data->ru[mid];
        if (cmp<0) hi=mid;
        else lo=mid+1;
    }
    return NULL;
}

/* Resolve vowel colour while the neighbouring consonant and the word's
 * syllables are still available, before NEWSPEAK splits the phones. */
static void ru_colour_vowels(uint8_t *phones, unsigned count, unsigned stress)
{
    unsigned syllable=0, previous=PH_SIL;
    for (unsigned i=0;i<count;++i) {
        unsigned phone=phones[i]&63u;
        if (phones[i]&SYB) ++syllable;
        if (previous==PH_ZH || previous==PH_SH || previous==PH_TS) {
            if (phone==PH_I) phone=PH_UH;
            else if (phone==PH_E) phone=PH_EH;
        } else if (phone==PH_E && stress && syllable!=stress && jv_phon(LG_RU,previous)->place==PL_PAL) {
            phone=PH_IH;
        }
        phones[i]=(uint8_t)((phones[i]&SYB)|phone);
        previous=phone;
    }
}
