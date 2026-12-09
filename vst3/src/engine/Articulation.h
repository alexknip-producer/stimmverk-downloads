/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* Per-slot pronunciation, timing and acoustic targets for the five voice models. */
#include "../DictionaryData.h"
#define SW_MAX JV_WORD_MAX_PHONES
#include "LyricData.h"
#include "VotraxTables.h"
_Static_assert(PH_EN_AE_BACK == 62, "Preserve the editor and dictionary phoneme IDs");

#define LYR_LEN JV_LYRIC_BYTES
static JV_TLS char (*lyr_txt)[LYR_LEN];
static JV_TLS uint8_t *lyr_gen;

/* ---------------------------------------------------------------------------------------------- phonemes --- */
enum { PC_SIL, PC_VOW, PC_GLI, PC_LIQ, PC_TAP, PC_TRL, PC_NAS, PC_PLO, PC_FRI, PC_ASP, PC_AFF };
/* the place of articulation (a sagittal head: the lips, the tongue's tip, blade, body, the velum, the glottis); bit 7
 * rounded lips */
enum { PL_NONE, PL_LAB, PL_LABDEN, PL_DEN, PL_ALV, PL_POST, PL_PAL, PL_VEL, PL_UVU, PL_GLO };
#define PL_RND 0x80u
typedef struct {
    uint16_t f1, f2, f3;         /* formant targets, Hz (adult male; SHIFT moves them); f1 0: the next vowel's (h) */
    uint8_t cls;                 /* PC_* */
    uint8_t av;                  /* voicing, /255 (a plosive's: its voice bar) */
    uint8_t af;                  /* frication (a plosive's: its burst; h: aspiration), /255 */
    uint8_t ff, fbw;             /* the frication's resonance and bandwidth, /50 Hz */
    uint8_t dur;                 /* ms: a consonant's steady part (a plosive's closure) */
    uint8_t bwm;                 /* the formants' bandwidths x /16 (nasals, laterals: wider) */
    uint8_t place;               /* PL_* | PL_RND */
} phon_t;
/* vowels: Spanish / Japanese (Quilis; Japanese u unrounded) and English (Peterson & Barney 1952, Hillenbrand et al.
 * 1995, adult male); consonants after Klatt (1980) and Stevens, Acoustic Phonetics (1998): the loci of F2 (labial
 * ~900, alveolar ~1750, velar ~2000 Hz), the bursts' and fricatives' spectral peaks */
static const phon_t PHON[PH_COUNT] = {
    [PH_SIL] = {0, 0, 0, PC_SIL, 0, 0, 0, 0, 50, 16, PL_NONE},
    [PH_A] = {810, 1350, 2550, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE},
    [PH_E] = {510, 1880, 2600, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE},
    [PH_I] = {300, 2250, 3000, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE},
    [PH_O] = {540, 940, 2500, PC_VOW, 255, 0, 0, 0, 0, 16, PL_RND},
    [PH_U] = {330, 800, 2300, PC_VOW, 255, 0, 0, 0, 0, 16, PL_RND},
    [PH_UJ] = {350, 1250, 2350, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE},
    [PH_IH] = {420, 2000, 2600, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE},
    [PH_EH] = {610, 1820, 2620, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE},
    [PH_AE] = {700, 1750, 2500, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE},
    [PH_EN_AE_BACK] = {720, 1570, 2480, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE},
    [PH_AA] = {780, 1150, 2500, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE},
    [PH_AO] = {610, 900, 2500, PC_VOW, 255, 0, 0, 0, 0, 16, PL_RND},
    [PH_UH] = {450, 1050, 2250, PC_VOW, 255, 0, 0, 0, 0, 16, PL_RND},
    [PH_AH] = {680, 1250, 2500, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE},
    [PH_ER] = {480, 1350, 1650, PC_VOW, 255, 0, 0, 0, 0, 16, PL_RND},
    [PH_AX] = {500, 1450, 2450, PC_VOW, 240, 0, 0, 0, 0, 16, PL_NONE},
    [PH_Y] = {270, 2200, 3000, PC_GLI, 245, 0, 0, 0, 40, 16, PL_PAL},
    [PH_W] = {300, 650, 2250, PC_GLI, 245, 0, 0, 0, 40, 16, PL_LAB | PL_RND},
    [PH_L] = {360, 1100, 2700, PC_LIQ, 225, 0, 0, 0, 55, 20, PL_ALV},
    [PH_RT] = {450, 1500, 2450, PC_TAP, 255, 0, 0, 0, 22, 16, PL_ALV},
    [PH_RR] = {450, 1500, 2450, PC_TRL, 255, 0, 0, 0, 80, 16, PL_ALV},
    [PH_RA] = {400, 1100, 1550, PC_LIQ, 235, 0, 0, 0, 60, 18, PL_POST | PL_RND},
    [PH_M] = {260, 1100, 2200, PC_NAS, 200, 0, 0, 0, 65, 30, PL_LAB},
    [PH_N] = {260, 1650, 2600, PC_NAS, 200, 0, 0, 0, 60, 30, PL_ALV},
    [PH_NY] = {260, 2050, 2900, PC_NAS, 200, 0, 0, 0, 65, 30, PL_PAL},
    [PH_NG] = {270, 2200, 2700, PC_NAS, 200, 0, 0, 0, 60, 30, PL_VEL},
    [PH_NM] = {280, 1400, 2500, PC_NAS, 210, 0, 0, 0, 60, 30, PL_UVU},
    [PH_P] = {250, 900, 2200, PC_PLO, 0, 150, 30, 60, 55, 16, PL_LAB},
    [PH_T] = {250, 1750, 2700, PC_PLO, 0, 230, 86, 32, 50, 16, PL_ALV},
    [PH_K] = {250, 1950, 2500, PC_PLO, 0, 230, 46, 16, 55, 16, PL_VEL},
    [PH_B] = {250, 900, 2200, PC_PLO, 90, 80, 30, 60, 40, 16, PL_LAB},
    [PH_D] = {250, 1750, 2700, PC_PLO, 90, 140, 86, 32, 35, 16, PL_ALV},
    [PH_G] = {250, 1950, 2500, PC_PLO, 90, 140, 46, 16, 40, 16, PL_VEL},
    [PH_F] = {300, 1000, 2300, PC_FRI, 0, 50, 140, 80, 80, 16, PL_LABDEN},
    [PH_S] = {300, 1650, 2700, PC_FRI, 0, 78, 116, 32, 85, 16, PL_ALV},
    [PH_SH] = {300, 1900, 2500, PC_FRI, 0, 217, 54, 12, 90, 16, PL_POST | PL_RND},
    [PH_H] = {0, 0, 0, PC_ASP, 0, 150, 0, 0, 60, 16, PL_GLO},
    [PH_X] = {300, 1300, 2400, PC_FRI, 0, 84, 32, 16, 75, 16, PL_VEL},
    [PH_TH] = {300, 1400, 2600, PC_FRI, 0, 34, 130, 90, 70, 16, PL_DEN},
    [PH_V] = {300, 1000, 2300, PC_FRI, 180, 34, 140, 80, 60, 16, PL_LABDEN},
    [PH_Z] = {300, 1650, 2700, PC_FRI, 180, 60, 116, 32, 70, 16, PL_ALV},
    [PH_ZH] = {300, 1900, 2500, PC_FRI, 180, 170, 54, 12, 70, 16, PL_POST | PL_RND},
    [PH_DH] = {300, 1400, 2600, PC_FRI, 190, 20, 130, 90, 50, 16, PL_DEN},
    [PH_CH] = {250, 1900, 2500, PC_AFF, 0, 0, 0, 0, 45, 16, PL_POST | PL_RND},
    [PH_TS] = {250, 1750, 2700, PC_AFF, 0, 0, 0, 0, 40, 16, PL_ALV},
    [PH_J] = {250, 1900, 2500, PC_AFF, 50, 0, 0, 0, 35, 16, PL_POST | PL_RND},
    [PH_RU_B] = {230, 2050, 2800, PC_PLO, 90, 80, 42, 50, 40, 16, PL_PAL},
    [PH_RU_P] = {230, 2100, 2800, PC_PLO, 0, 150, 42, 50, 55, 16, PL_PAL},
    [PH_RU_M] = {240, 1600, 2600, PC_NAS, 200, 0, 0, 0, 65, 30, PL_PAL},
    [PH_RU_V] = {280, 1600, 2800, PC_FRI, 180, 34, 150, 70, 60, 16, PL_PAL},
    [PH_RU_F] = {280, 1600, 2800, PC_FRI, 0, 50, 150, 70, 80, 16, PL_PAL},
    [PH_RU_D] = {240, 2250, 2900, PC_PLO, 90, 140, 110, 36, 35, 16, PL_PAL},
    [PH_RU_T] = {240, 2250, 2900, PC_PLO, 0, 230, 110, 36, 50, 16, PL_PAL},
    [PH_RU_Z] = {280, 2200, 3000, PC_FRI, 180, 60, 132, 20, 70, 16, PL_PAL},
    [PH_RU_S] = {280, 2200, 3000, PC_FRI, 0, 78, 132, 20, 85, 16, PL_PAL},
    [PH_RU_N] = {260, 2180, 2900, PC_NAS, 200, 0, 0, 0, 60, 30, PL_PAL},
    [PH_RU_L] = {300, 2080, 2950, PC_LIQ, 255, 0, 0, 0, 90, 16, PL_PAL},
    [PH_RU_R] = {350, 2050, 2850, PC_TRL, 255, 0, 0, 0, 80, 16, PL_PAL},
    [PH_RU_G] = {240, 2250, 2800, PC_PLO, 90, 140, 60, 32, 40, 16, PL_PAL},
    [PH_RU_K] = {240, 2250, 2800, PC_PLO, 0, 230, 60, 32, 55, 16, PL_PAL},
    [PH_RU_X] = {280, 2000, 2800, PC_FRI, 0, 84, 72, 24, 75, 16, PL_PAL},
    [PH_RU_SHCH] = {270, 2250, 3000, PC_FRI, 0, 217, 84, 16, 130, 16, PL_PAL},
};
/* (0.9.8) the fricatives' noise band-passed (formant_word_render: 1 - z^-2 into F4, ~+5 dB at their peaks) and their gains
 * halved (sy_tick), then af set for softer, more natural sibilants: s z ~5 dB under 0.9.7's (s ~-16 .. -20 dB of the vowel, ~6
 * kHz), sh zh ~2 dB; f th v dh and the jota as before against s (f, th weak: ~5 dB under s) */
static const phon_t JV_RU_VOWELS[] = {
    [PH_A]  = {810, 1350, 2550, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE},
    [PH_EH] = {510, 1880, 2600, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE},
    [PH_E]  = {425, 2190, 2860, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE},
    [PH_IH] = {360, 2050, 2750, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE}, /* unstressed е */
    [PH_I]  = {300, 2250, 3000, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE},
    [PH_UH] = {345, 1580, 2520, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE}, /* unrounded ы */
    [PH_O]  = {540, 940, 2500, PC_VOW, 255, 0, 0, 0, 0, 16, PL_RND},
    [PH_U]  = {330, 800, 2300, PC_VOW, 255, 0, 0, 0, 0, 16, PL_RND},
    [PH_AE] = {780, 1480, 2600, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE},
    [PH_AH] = {610, 1450, 2500, PC_VOW, 255, 0, 0, 0, 0, 16, PL_NONE}, /* explicit [ɐ] */
    [PH_AX] = {475, 1500, 2450, PC_VOW, 240, 0, 0, 0, 0, 16, PL_NONE}, /* explicit [ə] */
};
static const phon_t JV_RU_L={380,1250,2850,PC_LIQ,255,0,0,0,90,16,PL_ALV};
static const phon_t JV_RU_CH={250,2250,2900,PC_AFF,0,0,0,0,45,16,PL_PAL};

static const phon_t *jv_ru_profile(unsigned phone)
{
    if (phone < NELEM(JV_RU_VOWELS) && JV_RU_VOWELS[phone].f1) return &JV_RU_VOWELS[phone];
    if (phone >= PH_RU_B && phone <= PH_RU_SHCH) return &PHON[phone];
    if (phone == PH_L) return &JV_RU_L;
    if (phone == PH_CH) return &JV_RU_CH;
    return NULL;
}
/* German R uses one clear tap, not a Russian-style trill; English R stays a
 * smooth rhotic with a lower third formant. */
static const phon_t JV_DE_R={450,1650,2600,PC_TAP,137,0,0,0,55,16,PL_ALV};
static const uint8_t JV_DE_R_CLUSTER_VOICING=194;
static const phon_t JV_FR_R={450,1550,2500,PC_TAP,255,0,0,0,42,16,PL_POST};
static const phon_t JV_EN_R={400,1200,1450,PC_LIQ,235,0,0,0,80,18,PL_POST | PL_RND};
/* Softer H in both synthesis modes, without changing German CH or other noise. */
static int32_t jv_h_aspiration(uint32_t lang, uint32_t code, int32_t gain) {
    return (lang == LG_DE || lang == LG_EN) && code == PH_H ? gain >> 2 : gain;
}
static const phon_t *jv_phon(uint32_t lang, uint32_t code) {
    if (lang == LG_DE && code == PH_RT) return &JV_DE_R;
    if (lang == LG_FR && code == PH_RT) return &JV_FR_R;
    if (lang == LG_EN && code == PH_RA) return &JV_EN_R;
    if (lang == LG_RU) {
        const phon_t *profile=jv_ru_profile(code);
        if (profile) return profile;
    }
    return &PHON[code];
}
/* Shift relative to the current vowel along A-I-E-A-O-U. Multiplicative
 * interpolation retains the source vowel's individual colour at neutral. */
static void jv_smear(uint32_t lang, int32_t *f) {
    double offset=(jv_control_values[JV_CTRL_SMEAR]-.5)*6;
    if (fabs(offset)<1e-12) return;
    static const uint8_t ring[6]={PH_A,PH_I,PH_E,PH_A,PH_O,PH_U};
    int base=0;double best=1e30;
    for(int k=0;k<6;++k){
        const phon_t *p=jv_phon(lang,ring[k]);double a=(double)f[0]/p->f1-1,b=(double)f[1]/p->f2-1,c=(double)f[2]/p->f3-1;
        double score=a*a+b*b+c*c;if(score<best){best=score;base=k;}
    }
    double position=base+offset;position-=floor(position/6)*6;
    int first=(int)floor(position);double fraction=position-first;
    const phon_t *from=jv_phon(lang,ring[base]),*a=jv_phon(lang,ring[first]),*b=jv_phon(lang,ring[(first+1)%6]);
    int origin[3]={from->f1,from->f2,from->f3},left[3]={a->f1,a->f2,a->f3},right[3]={b->f1,b->f2,b->f3};
    for(int j=0;j<3;++j)f[j]=(int32_t)lround(f[j]*((left[j]+(right[j]-left[j])*fraction)/origin[j]));
}
static int ph_vowel(uint32_t c) { return c < PH_COUNT && PHON[c].cls == PC_VOW; }
/* an affricate's fricative */
static uint32_t ph_fric(uint32_t c) { return c == PH_CH ? PH_SH : c == PH_TS ? PH_S : PH_ZH; }
static int ph_sonorant(uint32_t c)
{
    uint32_t k = c < PH_COUNT ? PHON[c].cls : PC_SIL;
    return k == PC_VOW || k == PC_GLI || k == PC_LIQ || k == PC_NAS;
}
_Static_assert(PH_COUNT <= SYB, "Phoneme IDs must fit below the syllable flag");

/* ----------------------------------------------------------------------------------- reading the words --- */
#include "SyllableReader.h"

/* A normalized input word may be a slice of the lyric without a trailing NUL. */
static int dict_compare(const char *word, size_t length, const char *key)
{
    int cmp = strncmp(word, key, length);
    return !cmp && key[length] ? -1 : cmp;
}

static uint32_t sy_en_find(const char *key, uint32_t length, uint8_t *out)
{
    const dict_data *data = jv_dictionaries();
    size_t lo = 0, hi = data->cmu_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const pronunciation_word *word = &data->cmu[mid];
        int cmp = dict_compare(key, length, word->key);
        if (!cmp) {
            memcpy(out, word->phones, word->count);
            return word->count;
        }
        if (cmp < 0) hi = mid;
        else lo = mid + 1;
    }
    return 0;
}

#include "LanguageRules.h"

/* word w (lower case letters, n) in lang -> out (SW_MAX), its phonemes; *ns its syllables (0: none, a word to skip) */
#include "RussianReader.h"
#include "WordReaders.h"
#include "Pronunciation.h"
#include "RussianDictionary.h"
#include "PhonemeTiming.h"

static unsigned sy_rule_word(unsigned lang, const char *w, unsigned n, uint8_t *out, uint32_t *ns)
{
    if (lang == LG_RU) return ru_read_word(w, n, out, ns);
    uint8_t tc[SW_MAX], tk[SW_MAX];
    unsigned m = jv_bare_tokens(lang,w,n,tc,tk);
    if (m) return jv_consonant_word(tc,m,out,ns);
    if (lang == LG_JA) return sy_ja(w,n,out,ns);
    if (lang == LG_EN) m = sy_en_rules(w,n,tc,tk);
    else if (lang >= LG_RU && lang < LG_N) m = sy_ext(lang,w,n,tc,tk);
    else m = sy_es_tok(w,n,tc,tk);
    return sy_syl(tc,tk,m,out,ns);
}

#include "PhonemeInput.h"
_Static_assert((int)JV_TAG_EXT < (int)PHONE_GROUP, "Route tags must fit below the packed word delimiters");

static int sy_ntel_spelling(unsigned lang, const char *normalized)
{
    return lang==LG_EN && strstr(normalized,"ntel")!=NULL;
}

static unsigned sy_resolve_word(unsigned lang, const char *w, unsigned n,
                                int voice, uint8_t *out, uint32_t *ns)
{
    *ns = 0;
    if (!n) return 0;
    if ((uint8_t)w[0]==JV_FR_WORD) {
        if (n!=JV_FR_WORD_BYTES) return 0;
        const dict_data *data=jv_dictionaries();
        unsigned index=0;
        for (unsigned i=2;i<n;++i) {
            if (w[i]<'a' || w[i]>'p') return 0;
            index=(index<<4)+(unsigned)(w[i]-'a');
        }
        if (index>=data->fr_count) return 0;
        const pronunciation_word *fr=&data->fr[index];
        if (lang!=LG_FR) return sy_rule_word(lang,fr->key,(unsigned)strlen(fr->key),out,ns);
        unsigned m=lex_transcribe(fr->phones,out,ns);
        if (w[1]!='a' && m && m<SW_MAX) {
            unsigned onset;
            switch(w[1]) {
            case 'c': case 's': onset=PH_S;break;
            case 'd': onset=PH_D;break;
            case 'j': onset=PH_ZH;break;
            case 'l': onset=PH_L;break;
            case 'm': onset=PH_M;break;
            case 'n': onset=PH_N;break;
            case 'q': onset=PH_K;break;
            case 't': onset=PH_T;break;
            default: return 0;
            }
            memmove(out+1,out,m);
            ++m;
            out[1]&=~SYB;
            out[0]=(uint8_t)(SYB|onset);
        }
        return m;
    }
    unsigned count = lang == LG_EN ? sy_en_find(w,n,out) : 0;
    uint16_t lexeme = lex_lookup(lang,w,n);
    const lex_entry *entry = &lexicon[lexeme];
    const uint8_t *phones = voice>=0 && entry->voice[voice].phones[0]
        ? entry->voice[voice].phones : entry->common.phones;
    if (phones[0]) return lex_transcribe(phones,out,ns);
    const de_word *de = de_base_lookup(lang,lexeme,w,n);
    if (de) return lex_transcribe(de->phones,out,ns);

    if (count) {
        /* Explicit phonetic input keeps its original letter-rule articulation. */
        uint8_t bare[SW_MAX], kind[SW_MAX];
        unsigned bare_count=jv_bare_tokens(lang,w,n,bare,kind);
        if (bare_count) return jv_consonant_word(bare,bare_count,out,ns);
        for (unsigned i=1;i<n;++i)
            if (w[i-1]=='z' && w[i]=='h') return sy_rule_word(lang,w,n,out,ns);
        for (unsigned i=0; i<count; ++i) *ns += (out[i] & SYB) != 0;
        return count;
    }
    if (lang==LG_RU) {
        const ru_word *word=ru_lookup(w,n);
        if (word && word->reading) { w=word->reading; n=(unsigned)strlen(w); }
        count=sy_rule_word(lang,w,n,out,ns);
        ru_colour_vowels(out,count,word && word->vowels==*ns ? word->stress : 0);
        return count;
    }
    return sy_rule_word(lang,w,n,out,ns);
}

static unsigned jv_word_base(unsigned lang, const char *w, unsigned n, uint8_t *out, uint32_t *ns)
{
    return sy_resolve_word(lang,w,n,lex_current_voice(),out,ns);
}

static void sy_manual_steps(uint8_t *out, unsigned n, uint32_t *ns)
{
    if (jv_control_values && jv_control_values[JV_CTRL_NEWSPEAK]>=.75) {
        for (unsigned i=0;i<n;++i) out[i] |= SYB;
        *ns = n;
    }
}

static unsigned sy_manual_word_for(int voice, unsigned lang, const char *w, unsigned n, uint8_t *out, uint32_t *ns, native_span *spans)
{
    if (spans) memset(spans,0,SW_MAX*sizeof *spans);
    unsigned count = sy_resolve_word(lang,w,n,voice,out,ns);
    sy_manual_steps(out,count,ns);
    return count;
}
static unsigned sy_manual_word(unsigned lang, const char *w, unsigned n, uint8_t *out, uint32_t *ns, native_span *spans)
{
    return sy_manual_word_for(lex_current_voice(),lang,w,n,out,ns,spans);
}
static unsigned sy_word(unsigned lang, const char *w, unsigned n, uint8_t *out, uint32_t *ns)
{
    return sy_manual_word(lang,w,n,out,ns,NULL);
}
/* --------------------------------------------------------------------------------------- the generator --- */
/* a phrase: templates of categories (N V A D P C: the banks' rows), filled from the theme with words that fit the
 * syllables left; a phrase as long as the pattern's notes; the last word fits exactly (or a vocable) */
static const char *const TPL_ES[] = {"DNA", "VDN", "DNV", "PDN", "CDNV", "DNPDN", "VPDN", "NV", "PDNA"};
static const char *const TPL_EN[] = {"CVDN", "DAN", "PDAN", "DNPDN", "CV", "VDN", "PDN", "DNPAN"};
static const char *const TPL_JA[] = {"NPV", "ANPV", "NPN", "NPNPV", "AN", "NPAN"};
#include "GeneratorWords.h"
static uint32_t sy_rnd(uint32_t *r)
{
    uint32_t x = *r ? *r : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *r = x;
    return x;
}
#include "PhraseWords.h"
typedef struct {
    const phrase_word *words;
    const phrase_group (*groups)[6];
    const char *const *patterns;
    unsigned patterns_count;
} phrase_bank;
static const phrase_bank phrase_banks[] = {
    {es_words, es_groups, TPL_ES, NELEM(TPL_ES)},
    {en_words, en_groups, TPL_EN, NELEM(TPL_EN)},
    {ja_words, ja_groups, TPL_JA, NELEM(TPL_JA)},
};

/* ------------------------------------------------------------------------------------- the singer state --- */
#define SY_N 16u                 /* a syllable's phonemes with the last one's coda carried */
enum { SS_HOLD, SS_ON };         /* (sing_t.st, a plosive's: closure 0, burst 1, aspiration 2) */
typedef struct {
    uint8_t lang, gen, pend, rst, gated;
    uint16_t to, tl;              /* TEXT: the word's place and length in the text */
    uint8_t wsy, wns, mel;       /* the word's next syllable, its syllables; a "-" (hold the vowel) */
    uint8_t prem, tpl, tps, fem; /* GEN: syllables left in the phrase, the template, its place; a feminine noun */
    uint16_t phr;                /* GEN: the phrase */
    uint32_t rng;                /* GEN: the dice */
    uint16_t nsy;                /* syllables sung since the start */
    uint16_t jv_trill_tick, jv_word_speed;
    jv_lyric_route route, coda_route;
    uint8_t jv_consonant_unit, jv_word_lang, jv_manual_lang, ntel_spelling;
    uint16_t ich_mask; /* one bit per phone in the current syllable */
    uint16_t lexeme;
    native_span native[SY_N];
    uint32_t native_blocks, native_age;
    uint32_t repeat_blocks;
    uint8_t repeat_index, repeat_onset;
    uint8_t lex_syllable_index, lex_syllable_count;
    uint8_t ph[SY_N], np, nu, cd;   /* the syllable: [the last one's coda] onset, its nucleus, its coda */
    uint8_t i, st, cdon, fast;   /* the phoneme sounding, its stage; the coda asked (released); the carried coda's end */
    uint32_t tb;                 /* blocks left of the phoneme (0: held) */
    int16_t f[3], ff, fb, bm;    /* as it sounds: F1 F2 F3, the frication's resonance and bandwidth (Hz), bandwidths x/16 */
    int16_t gv, ga, gf;          /* voicing, aspiration, frication, Q15: the block's end .. */
    int16_t pv, pa, pf;          /* .. its start (formant_render ramps across) */
    uint8_t live;                /* the articulation has started (from rest: the formants at the first target) */
    char w[24];                  /* the word (shown; the generator's, read from here) */
} sing_t;
static JV_TLS sing_t *sing;
#include "FormantTransition.h"
static JV_TLS formant_transition *sing_x;
/* (V10.40) a track's blocks since its last note, the times between its last notes (0: none yet), quick notes (the
 * formants glide quicker): note timing and formant transitions. Its own section: out of the merged globals (sing[] grown moved the UI's) */
typedef struct { uint16_t nb, ioi; } sing_io_t;
static JV_TLS sing_io_t *sing_io;
static JV_TLS uint8_t sy_quick;

/* sing_view: what the UI reads (the VOICE page; the CT head) */
static const sing_t *sing_view(const voice_slot *t) { return &sing[(uint32_t)(t - trk) % NTRK]; }
/* A legato transition can finish the preceding word's coda on the new note. */
static jv_lyric_route sy_sounding_route(const sing_t *s) { return s->i<s->fast ? s->coda_route : s->route; }
static uint32_t sing_phon(const sing_t *s) { return s->i < s->np ? s->ph[s->i] : PH_SIL; }

static uint32_t sy_ms(uint32_t ms) { return (ms * (1411u * 32u / CTL) + 512u) >> 10; }   /* ms -> blocks (CTL samples) */

static unsigned sy_manual_word_bytes(unsigned lang)
{
    return lang == LG_DE ? sizeof sing[0].w - 1 : 19;
}

/* the word w (text) to lower case letters for sy_word: '_' and apostrophes dropped */
static uint32_t sy_norm(const char *s, uint32_t n, char *d, uint32_t max)
{
    uint32_t i, m = 0;
    for (i = 0; i < n && s[i] && m + 1u < max; i++) {
        int c = s[i];
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c >= 'a' && c <= 'z') d[m++] = (char)c;
    }
    d[m] = 0;
    return m;
}
static uint32_t sy_norm_lang(uint32_t lang, const char *s, uint32_t n, char *d, uint32_t max)
{
    if (n>=JV_FR_WORD_BYTES && (uint8_t)s[0]==JV_FR_WORD && max>JV_FR_WORD_BYTES) {
        memcpy(d,s,JV_FR_WORD_BYTES);d[JV_FR_WORD_BYTES]=0;return JV_FR_WORD_BYTES;
    }
    if (lang==LG_EN && n && s[0]=='@' && (n==1 || !s[1]) && max>=2) {
        d[0]='@'; d[1]=0; return 1;
    }
    if(lang<LG_RU) return sy_norm(s,n,d,max);
    uint32_t i,m=0;
    for(i=0;i<n&&s[i]&&m+1u<max;i++) {
        int c=s[i];if(c>='A'&&c<='Z' && !(lang==LG_DE && i>0 && ((c=='R' && s[i-1]=='r') || (c=='Z' && s[i-1]=='z')))) c+=32;
        if((c>='a'&&c<='z')||(lang==LG_DE && (c=='R' || c=='Z'))||c=='~'||(c=='\''&&(lang==LG_GN||lang==LG_RU))) d[m++]=(char)c;
    }
    d[m]=0;return m;
}

typedef struct {
    uint8_t wok, wlang, wn, wnsy;   /* wph holds the word's (sing_t.w's) phonemes in wlang: n, ns, then them */
    uint8_t wph[SW_MAX];
    native_span native[SW_MAX];
} sw_t;
static JV_TLS sw_t *sing_w;

/* the next TEXT token at or after p in txt: its start (*a, *b its end, *mel "-"), 0 = none at or after p */
static int sy_routed_token(const char *txt, uint32_t p, uint32_t *a, uint32_t *b, uint32_t *mel, jv_lyric_route *route)
{
    uint32_t q;
    while (p<LYR_LEN && txt[p]) {
        unsigned tag=jv_read_route_tag(txt,p,LYR_LEN,route);
        if (tag) { p+=tag; continue; }
        unsigned c=(uint8_t)txt[p];
        if (c==JV_FR_WORD || c==PHONE_GROUP || c=='-' || c=='_' || c=='\'' ||
            (c>='a' && c<='z') || (c>='A' && c<='Z')) break;
        ++p;
    }
    if (!(p < LYR_LEN && txt[p]))
        return 0;
    q = p;
    *mel = txt[p] == '-';
    if ((uint8_t)txt[p]==JV_FR_WORD) {
        ++q;
        while (q<LYR_LEN && q-p<JV_FR_WORD_BYTES && txt[q]>='a' && txt[q]<='z') ++q;
    } else if ((uint8_t)txt[p]==PHONE_GROUP) {
        while (q<LYR_LEN && txt[q] && (uint8_t)txt[q]!=PHONE_END) ++q;
        if (q<LYR_LEN && txt[q]) ++q;
    } else if (*mel)
        q = p + 1u;
    else
        while (q < LYR_LEN && (txt[q] == '~' || txt[q] == '_' || txt[q] == '\'' || (txt[q] >= 'a' && txt[q] <= 'z') ||
                               (txt[q] >= 'A' && txt[q] <= 'Z')))
            q++;
    *a = p;
    *b = q;
    return 1;
}
static const phrase_word *pick_phrase_word(const phrase_bank *bank, unsigned theme,
                                          unsigned category, sing_t *s, int exact)
{
    phrase_group group = bank->groups[theme][category];
    if (!group.count) return NULL;
    unsigned index = sy_rnd(&s->rng) % group.count;
    for (unsigned i = 0; i < group.count; ++i) {
        const phrase_word *word = &bank->words[group.first + index];
        if (exact ? word->syllables == s->prem : word->syllables <= s->prem) return word;
        if (++index == group.count) index = 0;
    }
    return NULL;
}

/* Generate the repeatable eight-syllable phrase used when a MIDI lyric is empty. */
static void next_generated_word(sing_t *s, unsigned lang)
{
    if (!s->prem) {
        uint32_t phrase = s->phr++;
        uint32_t seed = 0x9e3779b1u ^ (lang * 0x85ebca77u) ^ (4u * 0xc2b2ae3du);
        s->prem = 8;
        s->rng = lang >= LG_RU ? seed ^ phrase : (seed ^ (phrase * 0x27d4eb2fu)) | 1u;
        s->tpl = UINT8_MAX;
        if (lang < LG_RU) sy_rnd(&s->rng);
    }
    if (lang >= LG_RU) {
        /* The first draw selects a variant, the second selects from all themes. */
        sy_rnd(&s->rng);
        unsigned index = sy_rnd(&s->rng) % 16;
        const char *word = SY_EXT_WORDS[lang - LG_RU];
        while (index--) word += strlen(word) + 1;
        str_cpy(s->w, word, sizeof s->w);
        --s->prem;
        return;
    }
    const phrase_bank *bank = &phrase_banks[lang - LG_ES];
    const phrase_word *word = NULL;
    unsigned category = 0;
    for (int attempt = 0; attempt < 10 && !word; ++attempt) {
        if (s->tpl == UINT8_MAX || !bank->patterns[s->tpl][s->tps]) {
            s->tpl = (uint8_t)(sy_rnd(&s->rng) % bank->patterns_count);
            s->tps = 0;
        }
        const char *categories = "NVADPC";
        char symbol = bank->patterns[s->tpl][s->tps++];
        category = (unsigned)(strchr(categories, symbol) - categories);
        unsigned theme = category >= 3 ? 8 : (sy_rnd(&s->rng) % 7 + 5) % 8;
        if (category < 3 && s->prem <= 2)
            word = pick_phrase_word(bank, theme, category, s, 1);
        if (!word) word = pick_phrase_word(bank, theme, category, s, 0);
        if (word && category == 0) s->fem = word->feminine;
    }
    for (unsigned attempt = 0; attempt < 6 && !word; ++attempt) {
        unsigned theme = (sy_rnd(&s->rng) % 7 + 5) % 8;
        word = pick_phrase_word(bank, theme, attempt % 2, s, 1);
    }
    str_cpy(s->w, word ? word->text : VOCABLE[lang - LG_ES], sizeof s->w);
    size_t length = strlen(s->w);
    if (word && lang == LG_ES && category == 2 && s->fem && length && s->w[length-1] == 'o')
        s->w[length-1] = 'a';
    s->prem -= word ? clamp(word->syllables, 1, s->prem) : 1;
}

/* the next word (or "-") of the lyric into s: its text, its syllables; 0 = none */
static int sy_word_next(const voice_slot *t, sing_t *s, uint32_t lang)
{
    uint32_t ns = 0, n = 0, tries, ti = (uint32_t)(t - trk) % NTRK;
    char nw[24];
    const char *txt = lyr_txt[ti];
    sw_t *sw = &sing_w[ti];
    sw->wok = 0;
    for (tries = 0; tries < 48u; tries++) {
        uint32_t p = 0, q = 0, mel = 0;
        s->mel = 0;
        if (txt[0]) {                            /* TEXT: its next token */
            if (!sy_routed_token(txt,(uint32_t)s->to+s->tl,&p,&q,&mel,&s->route)) {
                s->route=(jv_lyric_route){0};
                if (!sy_routed_token(txt,0,&p,&q,&mel,&s->route)) return 0;
            }
            if(jv_lyric_languages && jv_lyric_languages[ti][p]){
                uint8_t entry=jv_lyric_languages[ti][p];
                if(entry&0x80)s->jv_manual_lang=0;
                if(!s->jv_manual_lang)lang=entry&0x7f;
                else if(s->jv_word_lang)lang=s->jv_word_lang;
            }
            s->jv_word_speed=jv_lyric_speeds ? jv_lyric_speeds[ti][p]:0;
            s->jv_word_lang=(uint8_t)lang;
            s->mel = (uint8_t)mel;
            s->to = (uint16_t)p;
            s->tl = (uint16_t)(q - p);
            if (s->mel) {
                sw->wok = 0;
                s->wns = 1;
                s->wsy = 0;
                s->w[0] = '-';
                s->w[1] = 0;
                return 1;
            }
            {
                uint32_t i, m = 0;
                unsigned limit = sy_manual_word_bytes(lang);
                for (i = p; i < q && m < limit; i++)
                    s->w[m++] = txt[i];
                s->w[m] = 0;
            }
            if ((uint8_t)txt[p]==PHONE_GROUP) {
                s->lexeme=0;
                s->ntel_spelling=0;
                n=explicit_word(txt+p,q-p,sw->wph,sw->native,&ns);
                sy_manual_steps(sw->wph,n,&ns);
                sw->wn=(uint8_t)n; sw->wnsy=(uint8_t)ns;
                sw->wlang=(uint8_t)lang; sw->wok=1;
                s->wns=(uint8_t)ns; s->wsy=0;
                if (ns) return 1;
                continue;
            }
        } else {
            s->route=(jv_lyric_route){0};
            next_generated_word(s, lang);
        }
        unsigned length = sy_norm_lang(lang,s->w,sizeof s->w,nw,sizeof nw);
        s->lexeme = lex_lookup(lang,nw,length);
        s->ntel_spelling=sy_ntel_spelling(lang,nw);
        int voice = lex_route_voice(s->route);
        n = sy_manual_word_for(voice, lang, nw, length, sw->wph, &ns, sw->native);
        sw->wn = (uint8_t)n;
        sw->wnsy = (uint8_t)ns;
        sw->wlang = (uint8_t)lang;
        sw->wok = 1;
        if (ns) {
            s->wns = (uint8_t)ns;
            s->wsy = 0;
            return 1;
        }
    }
    return 0;
}

/* Map the German ich/ach distinction onto the resolved phones, before
 * either playback clock divides the word into syllables. */
static uint32_t sy_ich_mask(unsigned lang, const char *word, const uint8_t *phones,
                            unsigned count, uint16_t lexeme, int model)
{
    if (lang!=LG_DE || !*word) return 0;
    const de_word *de = de_base_lookup(lang,lexeme,word,strlen(word));
    if (de) return de->ich_mask;
    const char *ch=word;
    uint32_t mask=0;
    for (unsigned i=0;i<count;++i) {
        /* Consume chs pronounced /ks/ before matching a later ch in a compound. */
        if ((phones[i]&63)==PH_K && i+1<count && (phones[i+1]&63)==PH_S && ch) {
            const char *next_ch=strstr(ch,"ch");
            if (next_ch && next_ch[2]=='s') ch=next_ch+3;
        }
        if ((phones[i]&63)!=PH_X) continue;
        while (ch && (ch=strstr(ch,"ch")) && ch>word && ch[-1]=='s') ch+=2;
        if ((ch && ch>word && strchr("ienlr",ch[-1])) ||
            (i+1==count && (lexicon[lexeme].common.final_ich || lexicon[lexeme].voice[model].final_ich)))
            mask|=UINT32_C(1)<<i;
        if (ch) ch+=2;
    }
    return mask;
}

/* Read one bounded run of marked phones for either the note or speech clock. */
static unsigned decode_syllable(const uint8_t *word, const native_span *commands,
                                unsigned available, unsigned limit, uint8_t *phones,
                                native_span *native, unsigned *nucleus)
{
    unsigned count = 0, first_vowel = limit, first_sonorant = limit;
    while (count < available && count < limit) {
        uint8_t raw = word[count];
        if (count && (raw & SYB)) break;
        uint8_t phone = raw & 63u;
        phones[count] = phone;
        if (ph_vowel(phone) && first_vowel == limit) first_vowel = count;
        if (ph_sonorant(phone) && first_sonorant == limit) first_sonorant = count;
        ++count;
    }
    if (commands && count) memcpy(native, commands, count * sizeof *native);
    if (first_vowel < count) *nucleus = first_vowel;
    else if (first_sonorant < count) *nucleus = first_sonorant;
    else *nucleus = count ? count - 1 : 0;
    return count;
}

enum { NOTE_CODA_MAX = 4 };
typedef struct {
    uint8_t phones[SY_N - NOTE_CODA_MAX];
    native_span native[SY_N - NOTE_CODA_MAX];
    unsigned count, nucleus;
    uint16_t ich_mask;
} note_syllable;

static void read_note_syllable(unsigned lang, const sing_t *s, const sw_t *sw, note_syllable *out)
{
    unsigned marker = 0;
    uint8_t buf[SW_MAX];
    char nw[24];
    native_span local[SW_MAX];
    const native_span *native = sw->native;
    uint32_t ns, n, a;
    if (sw->wok && sw->wlang == lang) {
        n = sw->wn;
        ns = sw->wnsy;
        memcpy(buf, sw->wph, n);
        sy_manual_steps(buf, n, &ns);
    } else {
        n = sy_manual_word_for(lex_route_voice(s->route),lang,nw,sy_norm_lang(lang,s->w,sizeof s->w,nw,sizeof nw),buf,&ns,local);
        native = local;
    }
    for (a = 0; a < n; ++a) {
        if ((buf[a] & SYB) && marker++ == s->wsy) break;
    }
    unsigned limit = (uint8_t)s->w[0]==PHONE_GROUP || (n && native[0].entry) ? NELEM(out->phones) : 10u;
    unsigned m = decode_syllable(buf + a, native + a, n - a, limit,
                                 out->phones, out->native, &out->nucleus);
    out->ich_mask=0;
    if (lang==LG_DE && (uint8_t)s->w[0]!=PHONE_GROUP && m && memchr(out->phones,PH_X,m)) {
        sy_norm_lang(lang,s->w,sizeof s->w,nw,sizeof nw);
        uint32_t mask=sy_ich_mask(lang,nw,buf,n,s->lexeme,lex_route_voice(s->route));
        out->ich_mask=(uint16_t)((mask>>a)&((1u<<m)-1u));
    }
    out->count = m;
}

static void sy_reset(sing_t *s)
{
    s->to = s->tl = 0;
    s->jv_word_lang = s->jv_manual_lang = 0; s->jv_word_speed=0; s->route=(jv_lyric_route){0};
    s->wsy = s->wns = s->mel = 0;
    s->lexeme = s->lex_syllable_index = s->lex_syllable_count = 0;
    s->prem = 0;
    s->phr = 0;
    s->nsy = 0;
}
/* the phoneme i begins (its stage st): its time */
static JV_TLS int16_t sy_cx;                                    /* (V10.6y) the track's CONS - 100 %, 1/64 (core.h vcons_q6) */
/* Scale consonant time from half to full length as note spacing increases.
 * With no previous onset the reader uses the full length. */
static unsigned consonant_scale(unsigned interval)
{
    if (!interval || interval >= 145) return 256;
    unsigned scale = interval * 113 / 64;
    return scale < 128 ? 128 : scale;
}

static int16_t consonant_offset(unsigned duration_q6, unsigned scale)
{
    return (int16_t)((int)(duration_q6 * scale / 256) - 64);
}

static unsigned marked_duration(unsigned percent)
{
    return ((unsigned)clamp(percent, 10, JV_LYRIC_RATE_MAX) * 64 + 50) / 100;
}

static void set_consonant_timing(const voice_slot *slot, const sing_io_t *io, unsigned percent)
{
    unsigned scale = consonant_scale(io->ioi);
    unsigned duration = percent ? marked_duration(percent) : (unsigned)slot->settings.consonant_duration;
    sy_quick = scale < 192;
    sy_cx = consonant_offset(duration, scale);
}
static const lex_syllable *sy_model_syllable(const sing_t *s, int voice)
{
    static const lex_syllable empty = {0};
    const lex_layer *layer = &lexicon[s->lexeme].voice[voice];
    if (layer->syllables != s->lex_syllable_count || s->lex_syllable_index >= layer->syllables)
        return &empty;
    return &layer->syllable[s->lex_syllable_index];
}
#include "ConsonantArticulation.h"
static void jv_speed_cons(const sing_t *s,const sing_io_t *io) {
    if (s->jv_word_speed)
        sy_cx = consonant_offset(marked_duration(s->jv_word_speed), consonant_scale(io->ioi));
}
static void sy_shape_syllable(sing_t *s, unsigned lang, int model)
{
    /* Some sung diphthongs arrive at their sustained vowel before key-up. */
    if (sy_model_syllable(s, model)->hold_second_vowel &&
        s->cd < s->np && !s->native[s->cd].entry && ph_vowel(s->ph[s->cd])) {
        s->nu = s->cd;
        ++s->cd;
    }
    const lex_sound_rule *rule=sy_sound_rule(s,lang,model);
    if (rule && rule->fold_final && s->np==s->fast+rule->count+1u) --s->np;
}

/* Context for a transcribed word. Long explicit groups occupy consecutive
 * windows; the returned cursor also consumes a folded final consonant. */
static unsigned sy_word_syllable(sing_t *s, const uint8_t *phones, const native_span *spans,
                                 unsigned first, unsigned count, int model, int literal)
{
    unsigned nucleus;
    unsigned length = decode_syllable(phones + first, spans ? spans + first : NULL,
                                      count - first, SY_N, s->ph, s->native, &nucleus);
    unsigned end = first + length;
    s->np = (uint8_t)length;
    s->nu = (uint8_t)nucleus;
    s->cd=s->nu+1;
    if (!literal) sy_shape_syllable(s,s->jv_word_lang,model);
    return end;
}

/* NRL 7948, Table 8: in EY R the VS-6 uses the short I3 coupling vowel
 * in place of AY. The preceding-L cases have their own command sequences. */
static int vs6_prerhotic_i3(const sing_t *s)
{
    return s->jv_word_lang == LG_EN && s->i == s->nu + 1u && s->i + 1u < s->np &&
           s->ph[s->nu] == PH_E && s->ph[s->i] == PH_IH && s->ph[s->i + 1] == PH_RA &&
           (!s->nu || s->ph[s->nu - 1] != PH_L);
}

#include "StopArticulation.h"

static uint16_t timed_phone_blocks(const sing_t *s, unsigned lang, unsigned c, const phon_t *P)
{
    unsigned ms;
    int model = lex_route_voice(sy_sounding_route(s));
    stop_timing timing = phone_timing(lang, c, P);
    switch (s->st) {
    case STOP_BURST: ms = timing.burst_ms; break;
    case STOP_ASPIRATION: ms = timing.aspiration_ms; break;
    default: ms = timing.closure_ms; break;
    }
    /* A T in the onset needs only a brief closure. Codas retain their own
     * timing, including the measured F-to-T interval in Kraftwerk. */
    int short_t = model==JV_VTRX_VT06 && vs6_nonfinal_t(s,c) && !jv_en_weak_t(lang,s,c);
    if (short_t && !s->st && s->i>=s->fast && s->i<s->nu) ms=30;
    /* In the studio count, W starts under the decaying hiss. The vowel
     * arrives about 100 ms after the S opening. */
    if (model == JV_VTRX_SV02) {
        if (c == PH_S && s->i && sc02_en_final_ts(s, s->i - 1u))
            ms = 163; /* release hiss in the recorded English "robots" */
        if (c == PH_TS && s->st == 1 && s->i + 1u < s->np &&
            !s->native[s->i + 1u].entry && sc02_labial_onset(s->ph[s->i + 1u]))
            ms = lang == LG_DE && s->ph[s->i + 1u] == PH_V ? 92 : 120;
        if (sc02_labial_onset(c) && s->i && !s->native[s->i - 1u].entry &&
            s->ph[s->i - 1u] == PH_TS)
            ms = lang == LG_DE && c == PH_V ? 30 : 100;
    }
    if (model == JV_VTRX_VT06 && vs6_prerhotic_i3(s))
        ms = 30; /* short coupling interval; the production ROM time is unknown */
    const lex_sound_rule *rule=sy_sound_rule(s,lang,model);
    if (rule && !s->st && s->i+rule->nucleus>=s->nu && s->i<s->nu) {
        unsigned duration=rule->onset_ms[s->i+rule->nucleus-s->nu];
        if (duration) ms=duration;
    }
    if (rule && rule->affricate_release_ms && P->cls == PC_AFF && s->st == 1 && s->i < s->nu)
        ms = rule->affricate_release_ms;
    unsigned coda_ms = rule && s->i > s->nu ? rule->coda_ms[s->i - s->nu - 1u] : 0;
    if (coda_ms && !s->st) ms = coda_ms;
    const lex_layer *layer = &lexicon[s->lexeme].voice[model];
    if (layer->dental_ms && c==PH_DH && jv_en_dental_schwa(s,lang)) ms=layer->dental_ms;
    if (layer->coda_air_ms && c==layer->coda_air_phone && s->i>=s->cd &&
        (P->cls==PC_FRI || s->st==2))
        ms=layer->coda_air_ms;
    if (lang == LG_EN && c == PH_J && s->st == 1u) ms = 90u;
    /* A soft L directly before YA is a transition, not a separate "lye". */
    if (lang == LG_RU && c == PH_RU_L && s->i+1u<s->np && s->ph[s->i+1u]==PH_AE)
        ms=(ms*2u+2u)/3u;
    if (P->cls != PC_VOW)                                /* (V10.6y) CONS: the consonants 50 .. 400 % (sing_block) */
        ms = (ms * (uint32_t)(64 + sy_cx) + 63u) >> 6;   /* (rounded up: a timed phoneme never held, 0) */
    /* Speech Rate stretches the closure, but must not turn its brief release
     * into an audible extra "kh" at slow settings. */
    if (jv_en_weak_t(lang, s, c)) {
        if (s->st == 1u && ms > 8u) ms = 8u;
        if (s->st == 2u) ms = 1u;
    }
    if (short_t && s->st == STOP_BURST && ms > timing.burst_ms) ms = timing.burst_ms;
    if (short_t && s->st == STOP_ASPIRATION && ms > timing.aspiration_ms) ms = timing.aspiration_ms;
    /* The SC-02 reader opens T with one PA command. Bound the release
     * before a vowel, labial onset or S even at slow Speech Rate settings. */
    if (model == JV_VTRX_SV02 && c == PH_T && s->i + 1u < s->np &&
        sc02_t_follower(s->ph[s->i + 1u]) && !s->native[s->i + 1u].entry) {
        if (s->st == 1u && ms > 8u) ms = 8u;
        if (s->st == 2u && ms > 6u) ms = 6u;
    }
    const lex_syllable *syllable = sy_model_syllable(s,model);
    if (s->st == 2 && s->i + 1u == s->nu && syllable->aspiration_ms && c == syllable->short_aspirate)
        ms = syllable->aspiration_ms;
    /* Keep the transient short when Speech Rate stretches a German KR. */
    if (jv_de_kr_onset(lang, s, c)) {
        if (s->st == 1u && ms > 8u) ms = 8u;
        if (s->st == 2u && ms > 6u) ms = 6u;
    }
    if (lang != LG_EN)
        ms = ms * 7u / 8u;                               /* (Spanish, Japanese: a little quicker) */
    if (s->i < s->fast)
        ms = ms * 5u / 8u;                               /* the last syllable's coda, carried: quick */
    if (s->i + 1u == s->np && s->i > s->nu && ph_sonorant(c) && !coda_ms)
        ms = 80u;                                        /* final sonorant articulation */
    if (P->cls != PC_VOW && !ms) ms=1u; /* short consonants must advance */
    return (uint16_t)(ms ? sy_ms(ms) | 1u : 0u);
}

#include "PhonemeClock.h"

#include "NoteSyllable.h"

/* The VS-6 has no phoneme-duration register. Replay its articulation
 * (including stop closure and release) inside each editor repeat. */
static void sy_repeat_tick(sing_t *s, unsigned lang, const phon_t *phone, unsigned code)
{
    unsigned previous=s->repeat_index;
    s->repeat_index=s->repeat_onset=0;
    if (s->i>=s->np) return;
    native_span span=s->native[s->i];
    if (!native_model_repeat(span)) return;
    unsigned age=s->native_age;
    if (age<UINT32_MAX) ++s->native_age;
    native_interval run=native_interval_at(span,s->native_blocks,age);
    s->repeat_index=(uint8_t)(1+run.index);
    s->repeat_blocks=run.blocks;
    s->repeat_onset=s->repeat_index!=previous;
    if (span.entry!=REPEAT_VS6 || (phone->cls!=PC_PLO && phone->cls!=PC_AFF)) return;
    stop_timing timing = phone_timing(lang, code, phone);
    unsigned release_end = timing.closure_ms + timing.burst_ms;
    uint64_t elapsed = (uint64_t)(age - run.start) * (release_end + timing.aspiration_ms);
    if (elapsed < (uint64_t)timing.closure_ms * run.blocks) s->st = STOP_CLOSURE;
    else if (!timing.aspiration_ms || elapsed < (uint64_t)release_end * run.blocks) s->st = STOP_BURST;
    else s->st = STOP_ASPIRATION;
}

static void update_speech_gains(sing_t *s, unsigned kind, unsigned phone,
                                int voiced, int aspirated, int fricated)
{
    s->pv = s->gv;
    s->pa = s->ga;
    s->pf = s->gf;
    unsigned voice_shift = 1;
    if (voiced < s->gv) {
        if (kind == PC_FRI) voice_shift = 2;
        if (kind == PC_TAP || kind == PC_TRL) voice_shift = 0;
    }
    unsigned aspiration_shift = kind == PC_ASP && phone == PH_H ? 3 : 0;
    s->gv += (voiced - s->gv) >> voice_shift;
    s->ga += (aspirated - s->ga) >> aspiration_shift;
    int noise_delta = fricated - s->gf;
    unsigned noise_shift = noise_delta > 0 ? (kind == PC_FRI ? 2 : 0) : 1;
    s->gf += noise_delta >> noise_shift;
}

#include "PhonemeTargets.h"

static void sy_tick(const voice_slot *t, sing_t *s, uint32_t lang)
{
    uint32_t c, k, j, nxt = PH_A;
    const phon_t *P, *Q;
    formant_transition *transition = &sing_x[(uint32_t)(s - sing) % NTRK];
    phoneme_clock_tick(s, lang);
    c = sing_phon(s);
    P = jv_phon(lang, c);
    k = P->cls;
    sy_repeat_tick(s,lang,P,c);
    for (j = s->i; j < s->np && !ph_vowel(s->ph[j]); j++)  /* the vowel ahead (h, a release glides to it) */
        ;
    if (j < s->np)
        nxt = s->ph[j];
    else if (s->nu < s->np)
        nxt = s->ph[s->nu];
    Q = jv_phon(lang, nxt);
    if(jv_vowelless(s) && !Q->f1)Q=&PHON[PH_AX];
    const lex_layer *layer = &lexicon[s->lexeme].voice[lex_route_voice(sy_sounding_route(s))];
    phon_t ich;
    if (c==PH_X && (s->ich_mask & (1u<<s->i))) {
        ich=*P;ich.f2=2100;ich.f3=2900;ich.ff=64;ich.fbw=24;ich.place=PL_PAL;
        P=&ich;
    }
    if (layer->target_profile && c == layer->target_phone) P = &PHON[layer->target_profile];
    phoneme_targets target = acoustic_targets(s, lang, c, k, P, Q, t->settings.articulation * 258);
    int onset = !s->live;
    if (onset) {
        s->bm = P->bwm;
        s->gv = (int16_t)target.voicing;
        s->live = 1;
    }
    unsigned syllable = 3u * s->ph[0] + s->ph[s->nu % SY_N] + s->np;
    advance_formants(transition, s->f, target.formants, target.shift - 2 - sy_quick,
                     jv_control_values[JV_CTRL_PHONEME_GLIDE], syllable, onset);
    s->ff = (int16_t)target.noise_hz;
    s->fb = (int16_t)target.noise_width_hz;
    s->bm += (P->bwm - s->bm) >> 1;
    update_speech_gains(s, k, c, target.voicing, target.aspiration, target.frication);
}

/* Advance the desktop lyric clock once per control block. A new note consumes
 * a syllable; releasing the key opens its coda after the held vowel. */
static void sing_block(voice_slot *slot)
{
    size_t index = (size_t)(slot - trk);
    sing_t *s = &sing[index];
    unsigned lang = slot->settings.language;
    if (!lang) {
        if (s->lang) {
            memset(s, 0, sizeof *s);
            memset(&sing_x[index], 0, sizeof sing_x[index]);
        }
        return;
    }
    if (lang != s->lang || lyr_gen[index] != s->gen) {
        s->lang = (uint8_t)lang;
        s->gen = lyr_gen[index];
        s->rst = 1;
    }
    sing_io_t *timing = &sing_io[index];
    if (s->pend) {
        timing->ioi = timing->nb;
        timing->nb = 0;
        if (slot->voice.env_out < 512) s->live = 0;
    }
    if (timing->nb != UINT16_MAX) ++timing->nb;
    set_consonant_timing(slot, timing, s->jv_word_speed);
    if (s->pend) {
        s->pend = 0;
        if (s->rst) {
            sy_reset(s);
            s->rst = 0;
        }
        advance_note_syllable(slot, s, lang);
    }
    phoneme_clock_gate(s, slot->voice.active && slot->voice.gate);
    sy_tick(slot, s, s->jv_word_lang ? s->jv_word_lang : lang);
}
static void sing_note(const voice_slot *t) { sing[(uint32_t)(t - trk) % NTRK].pend = 1; }

/* Replacing a slot's text restarts its reader on the next note. */
static void lyr_set(uint32_t k, const char *s)
{
    char *dest = lyr_txt[k];
    unsigned n = 0;
    while (s && s[n] && n + 1 < LYR_LEN) {
        unsigned char c = (unsigned char)s[n];
        dest[n++] = c >= 32 || c == '\n' || c == '\r' ? (char)c : ' ';
    }
    memset(dest + n, 0, LYR_LEN - n);
    ++lyr_gen[k];
}
