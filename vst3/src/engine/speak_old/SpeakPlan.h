/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "../SpeakTimings.h"

enum { JV_SPEAK_SYLLABLE_US = 250000 };

/* Native keys can expand more than the rule reader: a single letter and
 * its separator can produce nine ROM-row runs. */
enum { JV_SPEAK_EVENTS = 5 * LYR_LEN };
typedef struct {
    uint32_t end;
    uint16_t first, last;
    uint8_t phone, stage, vowel, lang, pause, ich, soft_release;
    uint16_t lexeme;
    native_span native;
    uint8_t phone_end : 1; /* closure, burst and aspiration can belong to one chip command */
    jv_lyric_route route;
} jv_speak_event;
typedef struct {
    jv_speak_event events[JV_SPEAK_EVENTS];
    uint32_t count, index, block;
    uint32_t age;
} jv_speak_plan;

static void speak_emit(jv_speak_plan *plan, double *clock, double us, jv_speak_event event)
{
    *clock += us * (FS / (1000000.0 * CTL));
    event.end = (uint32_t)(*clock + .5);
    event.phone_end = event.pause;
    if (plan->count < JV_SPEAK_EVENTS &&
        event.end > (plan->count ? plan->events[plan->count-1].end : 0))
        plan->events[plan->count++] = event;
}

static unsigned speak_gap(const char *text, unsigned first, unsigned last, int edge, double rate)
{
    unsigned plain = 0, explicit_ms = 0;
    for (unsigned i = first; i < last; ++i) {
        unsigned pause = 0;
        switch (text[i]) {
        case '|':
            if (i+1 < last && text[i+1]>='0' && text[i+1]<='9') {
                unsigned ms = 0;
                while (i+1<last && text[i+1]>='0' && text[i+1]<='9')
                    { ms = ms*10u+(unsigned)(text[++i]-'0'); if (ms>5000) ms=5000; }
                if (ms > explicit_ms) explicit_ms = ms;
            } else pause = 180;
            break;
        case ',': if (!edge) pause = 120; break;
        case '.': case '?': case '!':
            if (!edge && (i+1<last || text[last]==' ' || !text[last])) pause = 220;
            break;
        case '-':
            if (!edge && i>0 && text[i-1]==' ' && text[i+1]==' ') pause = 160;
            break;
        case '\v': /* Unicode dash retained by the text bank, ignored by the lyric reader. */
            if (!edge && i>0 && text[i-1]==' ' && text[i+1]==' ') pause = 160;
            break;
        }
        if (pause > plain) plain = pause;
    }
    return (unsigned)fmax(1000*plain*rate, 1000*explicit_ms);
}

/* The lyric reader returns the spelling only. A duration prefix touches its word and
 * is interpreted here so the two manual modes keep their normal reader. */
static unsigned speak_word_percent(const char *text, unsigned first)
{
    unsigned digits = first;
    while (digits && text[digits-1] >= '0' && text[digits-1] <= '9') --digits;
    if (digits == first || !digits || (text[digits-1] != '/' && text[digits-1] != '\\'))
        return 100;
    unsigned percent = 0;
    for (unsigned i = digits; i < first; ++i) {
        percent = 10 * percent + (unsigned)(text[i] - '0');
        if (percent >= 5000) return 5000;
    }
    return percent ? percent : 100;
}

static unsigned speak_timing_key(unsigned lang, unsigned phone)
{
    if (lang == LG_RU) {
        switch (phone) {
        case PH_UH: return ST_RU_YERY;
        case PH_I: return ST_RU_I;
        case PH_U: return ST_RU_U;
        case PH_AE: return ST_RU_YA_SOFT;
        }
    } else if (lang == LG_DE) {
        switch (phone) {
        case PH_RT: return ST_DE_R_TAP;
        case PH_AX: return ST_DE_SCHWA;
        case PH_ER: return ST_DE_OE_LONG; /* German reader's ö */
        case PH_UJ: return ST_DE_UE_LONG; /* German reader's ü */
        }
    }
    return speak_phone_timing[phone];
}

/* Two articulation targets can represent a single diphthong or affricate.
 * Look only at adjacent phones within the same syllable. */
static int speak_pair_key(unsigned lang, unsigned a, unsigned b)
{
    if (lang == LG_EN) {
        if (a==PH_E && b==PH_IH) return ST_EN_EY;
        if (a==PH_AA && b==PH_IH) return ST_EN_AY;
        if (a==PH_AA && b==PH_UH) return ST_EN_AW;
        if (a==PH_O && b==PH_UH) return ST_EN_OW;
        if (a==PH_AO && b==PH_IH) return ST_EN_OY;
    } else if (lang == LG_DE) {
        if (a==PH_A && b==PH_I) return ST_DE_AI;
        if (a==PH_A && b==PH_U) return ST_DE_AU;
        if ((a==PH_O && b==PH_I) || (a==PH_EH && b==PH_U)) return ST_DE_OY;
        if (a==PH_P && b==PH_F) return ST_DE_PF;
    }
    return -1;
}

static void speak_phone(jv_speak_plan *plan, double *clock, double us, jv_speak_event event, int linked_ts)
{
    unsigned first = plan->count;
    if (event.native.entry) {
        /* Reserve a control block for each hardware write, even at max speed. */
        speak_emit(plan,clock,fmax(us,event.native.count*(1000000.0*CTL/FS)),event);
        if (plan->count>first) plan->events[first].phone_end=1;
        return;
    }
    const phon_t *p = jv_phon(event.lang,event.phone);
    if (p->cls==PC_PLO || p->cls==PC_AFF) {
        unsigned closure=p->dur, burst=sy_burst_ms(event.lang,event.phone,p);
        unsigned air=sy_aspiration_ms(event.lang,p);
        /* Coarticulation moves the release within this phone's period. */
        double stop=linked_ts ? .25*closure : closure;
        double weight=stop+burst+air;
        speak_emit(plan,clock,us*stop/weight,event);
        event.stage=1;
        speak_emit(plan,clock,us*burst/weight,event);
        if (air) {
            event.stage=2;
            speak_emit(plan,clock,us*air/weight,event);
        }
    } else speak_emit(plan,clock,us,event);
    if (plan->count > first) plan->events[plan->count-1].phone_end = 1;
}

typedef struct {
    jv_speak_event event;
    double weight;
} speak_unit;

static void speak_syllable(jv_speak_plan *plan, double *clock, const speak_unit *units,
                           unsigned count, double us, int linked_ts, double tight)
{
    unsigned nucleus = 0;
    double onset = 0, body = 0;
    while (nucleus < count && !ph_vowel(units[nucleus].event.phone))
        onset += units[nucleus++].weight;
    for (unsigned i = nucleus; i < count; ++i) body += units[i].weight;

    /* Keep the vowel attack close to the beat even after a cluster. Both
     * groups share the same pulse and retain their internal VT06 proportions. */
    double onset_us = body ? fmin(us * .10, us * onset / (onset + body)) : us;
    double vowel_us=0, consonant_us=0;
    for (unsigned i = 0; i < count; ++i) {
        double scale = i < nucleus ? onset_us / onset : (us - onset_us) / body;
        if (ph_vowel(units[i].event.phone)) vowel_us += units[i].weight * scale;
        else consonant_us += units[i].weight * scale;
    }
    double vowel_scale=fmin(1,tight), consonant_scale=1;
    if (tight>1 && vowel_us && consonant_us) {
        double target=fmax(vowel_us*.1,fmin(us-consonant_us*.1,vowel_us*tight));
        vowel_scale=target/vowel_us;
        consonant_scale=(us-target)/consonant_us;
    }
    double freed=tight<1 ? vowel_us*(1-tight) : 0;
    for (unsigned i = 0; i < count; ++i) {
        double scale = i < nucleus ? onset_us / onset : (us - onset_us) / body;
        double duration=units[i].weight * scale *
                        (ph_vowel(units[i].event.phone) ? vowel_scale : consonant_scale);
        if (i==count-1) duration+=freed;
        speak_phone(plan,clock,duration,units[i].event,linked_ts && i==0);
    }

}

static void speak_compile(jv_speak_plan *plan, const char *text, const uint8_t *languages,
                          const uint16_t *speeds, unsigned language, double rate, double tight)
{
    plan->count=plan->index=plan->block=0;
    unsigned first,last,melisma,at=0,previous=0,previous_phone=PH_SIL;
    unsigned sc01_group_percent=100;
    int have_word=0;
    double clock=0;
    jv_lyric_route route={0}, last_route={0};
    while (sy_routed_token(text,at,&first,&last,&melisma,&route)) {
        at=last;
        if (melisma) continue;
        unsigned lang=languages && languages[first] ? languages[first]&0x7f : language;
        char word[LYR_LEN];
        uint8_t phones[SW_MAX];
        unsigned syllables=0,n,len=0;
        native_span spans[SW_MAX]={0};
        uint16_t lexeme=0;
        int voice=lex_route_voice(route);
        if ((uint8_t)text[first]==PHONE_GROUP) {
            word[0]=0;
            n=explicit_word(text+first,last-first,phones,spans,&syllables);
        } else {
            len=sy_norm_lang(lang,text+first,last-first,word,sizeof word);
            n=sy_resolve_word(lang,word,len,0,voice,phones,&syllables);
            lexeme=lex_lookup(lang,word,len);
        }
        if (!n) continue;
        jv_speak_event event={0,(uint16_t)first,(uint16_t)last,PH_SIL,0,PH_SIL,(uint8_t)lang,1,0,0};
        event.route=have_word ? last_route : route;
        unsigned gap=speak_gap(text,previous,first,!have_word,rate);
        if (gap) {
            speak_emit(plan,&clock,gap,event);
            previous_phone=PH_SIL;
        }
        event.route=last_route=route;
        event.pause=0;
        event.lexeme=lexeme;
        have_word=1;
        previous=last;
        double word_rate=speeds && speeds[first] ? speeds[first]/100.0 : rate;
        if (n==1 && sc01_is_port_write(spans[0]) && voice==JV_VTRX_SV01) {
            if (text[first+1]!=SC01_HEX_CONTINUATION)
                sc01_group_percent=speak_word_percent(text,first);
            event.native=spans[0];
            event.phone=phones[0]&63u;
            event.vowel=ph_vowel(event.phone) ? event.phone : PH_SIL;
            double us=16.0*sc01_tick_length(event.native.first&63)*(1000000.0/SC01_CLOCK);
            unsigned before=plan->count;
            speak_emit(plan,&clock,fmax(1000000.0*CTL/FS,us*word_rate*sc01_group_percent/100.),event);
            if (plan->count>before) plan->events[before].phone_end=1;
            previous_phone=event.phone;
            continue;
        }
        const double syllable_us=JV_SPEAK_SYLLABLE_US * word_rate * speak_word_percent(text,first) / 100.;
        speak_unit units[SW_MAX];
        unsigned count=0;
        double second_weight=0;
        int linked_ts=lang==LG_DE && previous_phone==PH_S && (phones[0]&63u)==PH_TS;
        const char *ch=word;
        unsigned ch_index=0;
        uint8_t front_ch[SW_MAX];
        unsigned ch_count=0;
        if (lang==LG_DE) {
            while (ch_count<SW_MAX && (ch=strstr(ch,"ch"))) {
                if (ch==word || ch[-1]!='s') {
                    front_ch[ch_count++]=ch>word && strchr("ienlr",ch[-1])!=NULL;
                }
                ch+=2;
            }
        }
        for (unsigned i=0; i<n; ++i) {
            unsigned ph=phones[i]&63u, next=i+1<n ? phones[i+1]&63u : PH_SIL;
            if (ph>=PH_COUNT) continue;
            if ((phones[i]&SYB) && count) {
                speak_syllable(plan,&clock,units,count,syllable_us,linked_ts,tight);
                count=0;
                linked_ts=0;
            }
            event.phone=(uint8_t)ph; event.stage=0; event.ich=0;
            event.soft_release=lexicon[lexeme].common.soft_release && ph==lexicon[lexeme].common.soft_release;
            event.vowel=ph_vowel(ph) ? (uint8_t)ph : PH_SIL;
            for (unsigned j=i+1; !event.vowel && j<n; ++j)
                if (ph_vowel(phones[j]&63u)) event.vowel=phones[j]&63u;
            event.native=spans[i];
            if (event.native.entry) {
                double weight=native_weight(event.native);
                /* Named SV01/VS-6 repeats may share a syllable with ordinary
                 * phones, whose table weights are expressed in microseconds. */
                if (native_model_repeat(event.native))
                    weight*=1000.*NATIVE_FRAME_MS;
                units[count++]=(speak_unit){event,weight};
                previous_phone=ph;
                continue;
            }
            unsigned key=speak_timing_key(lang,ph);
            if (lang==LG_DE && ph==PH_X && ch_index<ch_count) {
                event.ich=front_ch[ch_index++];
                if (event.ich) key=ST_DE_ICH;
            }
            // A recognized unstressed -er ending gets one vocalized R budget.
            if (lang==LG_DE && i+2==n && ph==PH_E && next==PH_RT &&
                len>3 && !strcmp(word+len-2,"er")) {
                event.phone=PH_AX;
                event.vowel=PH_AX;
                key=ST_DE_R_VOC;
                ++i;
            }
            double weight=vt06_duration_us[key];
            if (second_weight) {
                weight=second_weight;
                second_weight=0;
            } else if (i+1<n && !(phones[i+1]&SYB) && !native_model_repeat(spans[i+1])) {
                int pair=speak_pair_key(lang,ph,next);
                if (pair>=0) {
                    double total=vt06_duration_us[pair];
                    weight=total*(pair==ST_DE_PF ? .45 : 2./3);
                    second_weight=total-weight;
                }
            }
            units[count++]=(speak_unit){event,weight};
            previous_phone=event.phone;
        }
        if (count) speak_syllable(plan,&clock,units,count,syllable_us,linked_ts,tight);
        if (plan->count && plan->events[plan->count-1].pause) previous_phone=PH_SIL;
    }
    if (have_word) {
        unsigned gap=speak_gap(text,previous,(unsigned)strlen(text),1,rate);
        jv_speak_event event={0,0,0,PH_SIL,0,PH_SIL,(uint8_t)language,1,0,0};
        event.route=last_route;
        if (gap) speak_emit(plan,&clock,gap,event);
    }
}
