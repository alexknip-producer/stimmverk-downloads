/* SPDX-License-Identifier: GPL-3.0-only */
/* This flag describes only an explicitly isolated consonant unit. Normal
 * word syllables follow the original VOICE articulation state machine. */
static int jv_vowelless(const sing_t *s) { return s->jv_consonant_unit; }
static int jv_timed_nucleus(const sing_t *s,uint32_t cls) {
    return jv_vowelless(s) && (cls==PC_PLO || cls==PC_AFF);
}
/* A T before schwa + L has a weak release. Also support phonetic spellings
 * such as "jentelmen": written NTEL before EH + L is still a weak T,
 * unlike the stressed T in "hotel". */
static int jv_en_weak_t(uint32_t lang,const sing_t *s,uint32_t c) {
    if(lang!=LG_EN || c!=PH_T || s->i+2u>=s->np || s->ph[s->i+2u]!=PH_L)return 0;
    if(s->ph[s->i+1u]==PH_AX)return 1;
    return s->ph[s->i+1u]==PH_EH && s->ntel_spelling;
}
/* For a carried coda, fast marks where the new syllable starts. Its first
 * syllable may belong to the next word: its onset must not shorten a final T. */
static int vs6_nonfinal_t(const sing_t *s, unsigned phone)
{
    if (phone != PH_T || s->i >= s->np || s->native[s->i].entry) return 0;
    if (s->i < s->fast)
        return s->i + 1u < s->fast || s->lex_syllable_index > 0;
    return s->i + 1u < s->np || s->lex_syllable_index + 1u < s->lex_syllable_count;
}
/* Preserve voicing across German KR/GR before a vowel, as in Kraftwerk. */
static int jv_de_r_cluster(uint32_t lang,const sing_t *s,uint32_t c) {
    return lang==LG_DE && c==PH_RT && s->i>0 && s->i+1u<s->np &&
        (s->ph[s->i-1u]==PH_K || s->ph[s->i-1u]==PH_G) && ph_vowel(s->ph[s->i+1u]);
}
/* A lighter K release leads into the hard German R without an extra KH. */
static int jv_de_kr_onset(uint32_t lang,const sing_t *s,uint32_t c) {
    return lang==LG_DE && c==PH_K && s->i+2u<s->np &&
        s->ph[s->i+1u]==PH_RT && ph_vowel(s->ph[s->i+2u]);
}
static uint32_t jv_fric(uint32_t lang,uint32_t c) {
    return lang==LG_RU && c==PH_CH ? PH_RU_SHCH:ph_fric(c);
}

/* Either half of the English syllable /ðə/, including after a carried coda. */
static int jv_en_dental_schwa(const sing_t *s, unsigned lang) {
    return lang == LG_EN && s->nu > 0 && s->nu + 1u == s->np &&
           (s->i + 1u == s->nu || s->i == s->nu) &&
           s->ph[s->nu - 1u] == PH_DH && s->ph[s->nu] == PH_AX;
}

/* The spelling of German W resolves to V; English W is a voiced glide. */
static int sc02_labial_onset(unsigned phone)
{
    return phone == PH_V || phone == PH_W;
}

/* CMUdict spells the English final affricate as two phones (T S).
 * Keep explicit per-note phones and timed repeats independent. */
static int sc02_en_final_ts(const sing_t *s, unsigned t)
{
    return s->jv_word_lang == LG_EN && s->wsy == s->wns && t > s->nu &&
           t + 2u == s->np && s->ph[t] == PH_T && s->ph[t + 1u] == PH_S &&
           !s->native[t].entry && !s->native[t + 1u].entry;
}

static int sc02_t_follower(unsigned phone)
{
    return ph_vowel(phone) || sc02_labial_onset(phone) || phone == PH_S;
}

typedef struct {
    uint8_t model, language, phones[SY_N], count, nucleus;
    uint8_t single_syllable, fold_final, suffix;
    uint16_t onset_ms[SY_N];
    uint8_t affricate_release_ms;
    uint8_t coda_ms[SY_N]; /* indexed from the first phone after the nucleus */
    uint8_t muted_coda, vowel_profile, frication, pulse_delay;
} lex_sound_rule;

static const lex_sound_rule sound_rules[] = {
#include "engine/SoundRules.inc"
};

/* Match the nucleus and an optional repeated final closure. A suffix can
 * start after a carried coda; a whole syllable starts at the reader's onset. */
static const lex_sound_rule *sy_sound_rule(const sing_t *s, unsigned lang, int model)
{
    for (unsigned i=0;i<NELEM(sound_rules);++i) {
        const lex_sound_rule *rule=&sound_rules[i];
        if (rule->model!=model || rule->language!=lang || s->nu<rule->nucleus) continue;
        unsigned start=s->nu-rule->nucleus, end=start+rule->count;
        if (!rule->suffix && start!=s->fast) continue;
        if (rule->single_syllable && s->wns!=1) continue;
        if (s->np!=end && !(rule->fold_final && s->np==end+1 && s->ph[end]==rule->phones[rule->count-1]))
            continue;
        if (!memcmp(s->ph+start,rule->phones,rule->count)) return rule;
    }
    return NULL;
}

/* The ROMs' English R lowers F3. German taps and Russian trills use the
 * reader's coronal locus and its existing tongue-contact voicing envelope. */
static const phon_t *jv_chip_rhotic(const sing_t *s, unsigned phone) {
    if (s->jv_word_lang != LG_DE && s->jv_word_lang != LG_RU) return NULL;
    return phone == PH_RT || phone == PH_RR || phone == PH_RU_R
        ? jv_phon(s->jv_word_lang,phone) : NULL;
}

/* A word or a shared phoneme has a linguistic target. A named chip allophone,
 * ROM repeat or port write already supplies its own tract settings. */
static const phon_t *jv_ru_chip_profile(const sing_t *s, unsigned phone) {
    if (s->jv_word_lang!=LG_RU || (s->i<s->np && s->native[s->i].count)) return NULL;
    return jv_ru_profile(phone);
}

static int jv_chip_stop_release(unsigned phone, unsigned stage) {
    return stage && PHON[phone].cls == PC_PLO;
}
