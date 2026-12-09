/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

/* Read the editor's normalized spelling. A nasal vowel carries a trailing
 * tilde here, whether typed explicitly or produced from a spelling like ain. */
static unsigned french_tokens(const char *word, unsigned length, uint8_t *phones, uint8_t *kinds)
{
    unsigned count = 0;
    for (unsigned at = 0; at < length && count + 2 <= SW_MAX;) {
        char c = word[at++];
        if (c < 'a' || c > 'z') continue;
        if (at == length && length > 1 && strchr("estdx", c)) break;

        char next = at < length ? word[at] : 0;
        spelling_sound sound = default_spelling(LG_FR, c, next);
        if (next == '~' && sy_isv(c)) {
            sound.second = PH_NM;
            ++at;
        } else {
            switch (c) {
            case 'e':
                if (next == 'a' && length - at >= 2 && word[at+1] == 'u') {
                    sound.first = PH_O;
                    at += 2;
                } else if (next == 'i' || next == 'h' || next == 'u') {
                    if (next == 'h') sound.first = PH_EH;
                    if (next == 'u') sound.first = PH_ER;
                    ++at;
                }
                break;
            case 'o':
                if (next == 'e' && length - at >= 2 && word[at+1] == 'u') {
                    sound.first = PH_ER;
                    at += 2;
                } else if (next == 'u' || next == 'i') {
                    sound = next == 'u' ? (spelling_sound){PH_U, 0} : (spelling_sound){PH_W, PH_A};
                    ++at;
                }
                break;
            case 'c':
                if (next == 'h') { sound.first = PH_SH; ++at; }
                break;
            case 'g':
                if (next == 'n') { sound.first = PH_NY; ++at; }
                break;
            case 'z':
                if (next == 'h') { sound.first = PH_ZH; ++at; }
                break;
            case 'j':
                sound.first = PH_ZH;
                break;
            }
        }
        count = append_spelling(sound, sound.first == PH_I || sound.first == PH_U,
                                count, phones, kinds);
    }
    return count;
}
