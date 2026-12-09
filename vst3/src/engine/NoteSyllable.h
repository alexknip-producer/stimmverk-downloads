/* SPDX-License-Identifier: GPL-3.0-only
 * Original articulation calibration copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
#pragma once

/* Install the new syllable after any pending coda. Keep the recorded native
 * commands and ich/ach markings aligned when an old phone changes position. */
static void install_note_syllable(sing_t *s, const note_syllable *next, int playable)
{
    s->jv_consonant_unit = next->count != 0;
    for (unsigned i = 0; i < next->count; ++i) {
        if (ph_vowel(next->phones[i])) {
            s->jv_consonant_unit = 0;
            break;
        }
    }
    unsigned carry = 0;
    uint16_t mask = 0;
    if (playable && !s->jv_consonant_unit && s->i <= s->nu && s->cd < s->np) {
        carry = s->np - s->cd;
        if (carry > NOTE_CODA_MAX) carry = NOTE_CODA_MAX;
        mask = (s->ich_mask >> s->cd) & ((1u << carry) - 1);
        memmove(s->ph, s->ph + s->cd, carry);
        memmove(s->native, s->native + s->cd, carry * sizeof *s->native);
    }
    memcpy(s->ph + carry, next->phones, next->count);
    memcpy(s->native + carry, next->native, next->count * sizeof *s->native);
    s->fast = (uint8_t)carry;
    s->np = (uint8_t)(carry + next->count);
    s->nu = (uint8_t)(carry + next->nucleus);
    s->cd = s->nu + 1;
    s->ich_mask = (uint16_t)(mask | ((unsigned)next->ich_mask << carry));
}

static void advance_note_syllable(const voice_slot *slot, sing_t *s, unsigned lang)
{
    jv_lyric_route previous = s->route;
    if (s->wsy >= s->wns && !sy_word_next(slot, s, lang)) {
        s->np = s->nu = s->cd = s->i = 0;
        return;
    }

    if (s->mel) {
        /* A dash consumes a lyric step and re-sings the nucleus. Its coda
         * stays available for a later release or a new syllable. */
        ++s->wsy;
        ++s->nsy;
        s->cdon = 0;
        if (s->np) {
            s->i = s->nu;
            s->st = STOP_CLOSURE;
            s->tb = 0;
        }
        return;
    }

    size_t index = (size_t)(slot - trk);
    if (s->jv_word_lang) lang = s->jv_word_lang;
    jv_speed_cons(s, &sing_io[index]);
    note_syllable next;
    read_note_syllable(lang, s, &sing_w[index], &next);
    install_note_syllable(s, &next, index != 0);
    s->lex_syllable_index = s->wsy++;
    s->lex_syllable_count = s->wns;
    ++s->nsy;
    s->coda_route = previous;
    sy_shape_syllable(s, lang, lex_route_voice(s->route));
    s->i = s->st = s->cdon = 0;
    if (!index && s->np && jv_en_weak_t(lang, s, s->ph[0]))
        s->gf = s->pf = s->ga = s->pa = 0;
    phoneme_clock_enter(s, lang);
}
