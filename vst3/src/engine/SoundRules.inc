/* SPDX-License-Identifier: GPL-3.0-only */
/* Model corrections keyed by sound, so alternate spellings keep the same
 * articulation. A suffix may follow a carried consonant from a previous note. */
{.model=JV_VTRX_SV02, .language=LG_DE, .phones={PH_SH,PH_T,PH_O,PH_P},
 .count=4, .nucleus=2, .single_syllable=1, .fold_final=1, .onset_ms={60,204},
 .muted_coda=SC02_P},
{.model=JV_VTRX_SV02, .language=LG_EN, .phones={PH_DH,PH_AX},
 .count=2, .nucleus=1, .suffix=1, .onset_ms={100}, .vowel_profile=PH_EH,
 .frication=10, .pulse_delay=2},
/* Voiced onsets in the German chorus occupy the beginning of their notes. */
{.model=JV_VTRX_SV02, .language=LG_DE, .phones={PH_V,PH_I,PH_UH},
 .count=3, .nucleus=1, .onset_ms={144}},
{.model=JV_VTRX_SV02, .language=LG_DE, .phones={PH_Z,PH_IH,PH_N,PH_T},
 .count=4, .nucleus=1, .onset_ms={143}},
{.model=JV_VTRX_SV02, .language=LG_DE, .phones={PH_F,PH_I,PH_UH},
 .count=3, .nucleus=2, .onset_ms={149,98}},
/* Time on the first vowel of Meine and Heute before the formants move. */
{.model=JV_VTRX_VT06, .language=LG_DE, .phones={PH_M,PH_A,PH_IH},
 .count=3, .nucleus=2, .onset_ms={0,140}},
{.model=JV_VTRX_VT06, .language=LG_DE, .phones={PH_H,PH_AO,PH_UJ},
 .count=3, .nucleus=2, .onset_ms={0,320}},
/* Sung VS-6 countdown. Keep the F onset at its ordinary duration because
 * another sample overlaps it. The second vowel of vier holds until key-up. */
{.model=JV_VTRX_VT06, .language=LG_DE, .phones={PH_F,PH_I,PH_AX},
 .count=3, .nucleus=2, .onset_ms={0,196}},
{.model=JV_VTRX_VT06, .language=LG_DE, .phones={PH_D,PH_RT,PH_A,PH_IH},
 .count=4, .nucleus=2, .onset_ms={0,175}, .coda_ms={206}},
{.model=JV_VTRX_VT06, .language=LG_DE, .phones={PH_TS,PH_V,PH_A,PH_IH},
 .count=4, .nucleus=2, .affricate_release_ms=145, .onset_ms={0,80}, .coda_ms={206}},
{.model=JV_VTRX_VT06, .language=LG_DE, .phones={PH_A,PH_IH,PH_N,PH_S},
 .count=4, .nucleus=0, .coda_ms={200,173}},
