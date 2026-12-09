/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

/* The RU editor stores Russian spelling as ASCII. Single letters share a
 * phone with their literal transcription unless a longer spelling matches. */
static unsigned ru_letter(char letter)
{
    static const uint8_t alphabet[] = {
        PH_A, PH_B, PH_K, PH_D, PH_E, PH_F, PH_G, PH_H, PH_I, PH_Y,
        PH_K, PH_L, PH_M, PH_N, PH_O, PH_P, PH_K, PH_RR, PH_S, PH_T,
        PH_U, PH_V, PH_W, PH_X, PH_UH, PH_Z
    };
    return letter >= 'a' && letter <= 'z' ? alphabet[letter - 'a'] : PH_SIL;
}

static unsigned ru_before_h(char letter)
{
    switch (letter) {
    case 's': return PH_SH;
    case 'z': return PH_ZH;
    case 'k': return PH_X;
    case 'c': return PH_CH;
    case 'e': return PH_EH;
    default: return PH_SIL;
    }
}

/* A soft sign or front vowel selects the corresponding soft consonant.
 * CH and SHCH already have palatal targets in the Russian inventory. */
static unsigned ru_soft_phone(unsigned phone)
{
    static const uint8_t soft[PH_COUNT] = {
        [PH_B]=PH_RU_B, [PH_D]=PH_RU_D, [PH_F]=PH_RU_F, [PH_G]=PH_RU_G,
        [PH_K]=PH_RU_K, [PH_L]=PH_RU_L, [PH_M]=PH_RU_M, [PH_N]=PH_RU_N,
        [PH_P]=PH_RU_P, [PH_RR]=PH_RU_R, [PH_S]=PH_RU_S, [PH_T]=PH_RU_T,
        [PH_V]=PH_RU_V, [PH_X]=PH_RU_X, [PH_Z]=PH_RU_Z
    };
    return soft[phone] ? soft[phone] : phone;
}

/* Write final syllable starts directly into the caller's phone buffer. A
 * vowel starts a syllable with the preceding consonant or legal onset pair.
 * Keep room for both phones of an iotated vowel at the word limit. */
static unsigned ru_read_word(const char *text, unsigned length, uint8_t *out, uint32_t *syllables)
{
    unsigned count = 0, vowel_end = 0, nuclei = 0;
    int separated = 0;
    for (unsigned at = 0; at < length && count + 2 <= SW_MAX;) {
        char letter = text[at++];
        char next = at < length ? text[at] : 0;
        if (letter == '\'') {
            if (next == '\'') ++at;
            else if (count > vowel_end) out[count - 1] = (uint8_t)ru_soft_phone(out[count - 1]);
            separated = 1;
            continue;
        }

        unsigned phone = ru_letter(letter);
        int iotated = letter == 'e';
        unsigned digraph = next == 'h' ? ru_before_h(letter) : PH_SIL;
        if (digraph) {
            phone = digraph;
            ++at;
            if (phone == PH_SH && length - at >= 2 && text[at] == 'c' && text[at + 1] == 'h') {
                phone = PH_RU_SHCH;
                at += 2;
            }
            iotated = 0;
        } else if (letter == 't' && next == 's') {
            phone = PH_TS;
            ++at;
        } else if (letter == 'y' && (next == 'a' || next == 'e' || next == 'o' || next == 'u')) {
            phone = ru_letter(next);
            ++at;
            iotated = 1;
        }
        if (!phone) continue;

        if (iotated || phone == PH_I) {
            unsigned previous = count ? out[count - 1] & ~SYB : PH_SIL;
            if (!separated && count > vowel_end && previous != PH_Y) {
                unsigned soft = ru_soft_phone(previous);
                out[count - 1] = (uint8_t)soft;
                if (phone == PH_A && (soft != previous || soft == PH_CH || soft == PH_RU_SHCH))
                    phone = PH_AE;
            } else if (iotated && (separated || previous != PH_Y)) {
                out[count++] = PH_Y;
            }
        }
        separated = 0;
        out[count++] = (uint8_t)phone;
        if (ph_vowel(phone)) {
            if (nuclei) {
                unsigned onset = count - 1;
                if (onset > vowel_end) --onset;
                if (onset > vowel_end && onset_pair(out[onset - 1], out[onset])) --onset;
                out[onset] |= SYB;
            }
            ++nuclei;
            vowel_end = count;
        }
    }
    if (count) out[0] |= SYB;
    *syllables = nuclei ? nuclei : (count != 0);
    return count;
}
