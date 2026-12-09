/* SPDX-License-Identifier: GPL-3.0-only
 * Russian mapping from preview web/editor.html, lyricText().
 * Kept separate so pronunciation can be adjusted without touching the DSP.
 * Both cases use these same replacements. Empty entries drop hard/soft signs.
 * RU overrides э -> eh in TextBank.h to distinguish it from е -> e.
 * Russian vowel targets are editable in engine/Articulation.h (JV_RU_VOWELS).
 * RU additionally preserves ь as an apostrophe and ъ as two apostrophes.
 */
#pragma once
#include <array>
namespace voice {
inline constexpr std::array<const char*, 33> russianLatin = {
    /* а */ "a",  /* б */ "b",   /* в */ "v",    /* г */ "g",
    /* д */ "d",  /* е */ "e",   /* ё */ "yo",   /* ж */ "zh",
    /* з */ "z",  /* и */ "i",   /* й */ "j",    /* к */ "k",
    /* л */ "l",  /* м */ "m",   /* н */ "n",    /* о */ "o",
    /* п */ "p",  /* р */ "r",   /* с */ "s",    /* т */ "t",
    /* у */ "u",  /* ф */ "f",   /* х */ "kh",   /* ц */ "ts",
    /* ч */ "ch", /* ш */ "sh",  /* щ */ "shch", /* ъ */ "",
    /* ы */ "y",  /* ь */ "",    /* э */ "e",    /* ю */ "yu",
    /* я */ "ya"
};
inline constexpr const char* languageNames[] = {
    "ES", "EN", "JA", "RU", "DE", "FR", "ZH", "PT", "GN"
};
// The serialized language IDs remain 1–9. Other languages can still be selected in lyrics.
inline constexpr int menuLanguages[] = {
    4, 5, 2, 6,
    // 1 (ES), 3 (JA), 7 (ZH), 8 (PT), 9 (GN)
};
inline int menuLanguageIndex(int language) {
    for (int i=0;i<int(sizeof menuLanguages/sizeof *menuLanguages);++i) if(menuLanguages[i]==language)return i;
    return -1;
}
}
