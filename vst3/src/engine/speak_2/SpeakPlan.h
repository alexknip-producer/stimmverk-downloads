/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "../SpeakTimings.h"



/* Native keys can expand more than the rule reader: a single letter and
 * its separator can produce nine ROM-row runs. */
enum { JV_SPEAK_EVENTS = 5 * LYR_LEN };
typedef struct {
    uint32_t end;
    uint16_t first, last;
    uint8_t phone, stage, position, nucleus, lang, pause, ich;
    uint16_t lexeme;
    native_span native;
    uint8_t phone_end : 1; /* closure, burst and aspiration can belong to one chip command */
    uint8_t ntel_spelling : 1;
    uint8_t literal, syllable, syllables;
    jv_lyric_route route;
    float pitch, gain; /* target semitones and linear level */
} jv_speak_event;
typedef struct { double fixed_blocks, rate_blocks; } speak_duration;

static double speak_blocks(speak_duration d, double rate)
{
    return fmax(d.fixed_blocks,d.rate_blocks*rate);
}

typedef struct {
    jv_speak_event events[JV_SPEAK_EVENTS];
    speak_duration durations[JV_SPEAK_EVENTS];
    uint32_t count, index, block;
    uint32_t age, event_base;
    double rate, scheduled_rate, stage_start, stage_end, subblock;
} jv_speak_plan;


/* Only the editor builds these variable-length scores. At Note On the audio
 * thread resolves the rate into the engine's preallocated event clock. */
typedef struct {
    jv_speak_event sound;
    double us, scale;
    unsigned fixed_us;
    uint8_t global_rate;
} speak_step;
struct jv_speak_score {
    speak_step *steps;
    unsigned count, capacity;
    int failed;
};

void jv_speak_free(jv_speak_score *score)
{
    if (score) { free(score->steps); free(score); }
}

static void speak_emit(jv_speak_score *score, speak_step step, double us)
{
    if (score->failed) return;
    if (score->count == score->capacity) {
        unsigned capacity = score->capacity ? 2*score->capacity : 32;
        if (capacity > JV_SPEAK_EVENTS) capacity = JV_SPEAK_EVENTS;
        if (capacity == score->count) { score->failed=1; return; }
        speak_step *p = realloc(score->steps, capacity*sizeof *p);
        if (!p) { score->failed=1; return; }
        score->steps=p;
        score->capacity=capacity;
    }
    step.us=us;
    score->steps[score->count++]=step;
}
static unsigned speak_gap(const char *text, unsigned first, unsigned last, int edge, unsigned *fixed_us)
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
    *fixed_us = 1000*explicit_ms;
    return 1000*plain;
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

/* The base dictionary distinguishes short and long sounds that share a
 * synth phone. Manual MIDI still holds its nucleus until note release. */
static unsigned speak_de_vowel_key(unsigned phone, int is_long, unsigned usual)
{
    switch (phone) {
    case PH_A: case PH_AA: return is_long ? ST_DE_A_LONG : ST_DE_A_SHORT;
    case PH_E: return is_long ? ST_DE_E_LONG : usual;
    case PH_EH: return is_long ? ST_DE_AE_LONG : ST_DE_AE_SHORT;
    case PH_ER: return is_long ? ST_DE_OE_LONG : ST_DE_OE_SHORT;
    case PH_I: case PH_IH: return is_long ? ST_DE_I_LONG : ST_DE_I_SHORT;
    case PH_O: case PH_AO: return is_long ? ST_DE_O_LONG : ST_DE_O_SHORT;
    case PH_U: case PH_UH: return is_long ? ST_DE_U_LONG : ST_DE_U_SHORT;
    case PH_UJ: return is_long ? ST_DE_UE_LONG : ST_DE_UE_SHORT;
    default: return usual;
    }
}

/* Two articulation targets can represent a single diphthong or affricate.
 * Look only at adjacent phones within the same syllable. */
static int speak_pair_key(unsigned lang, unsigned a, unsigned b, int german_base)
{
    if (lang == LG_EN) {
        if (a==PH_E && b==PH_IH) return ST_EN_EY;
        if (a==PH_AA && b==PH_IH) return ST_EN_AY;
        if (a==PH_AA && b==PH_UH) return ST_EN_AW;
        if (a==PH_O && b==PH_UH) return ST_EN_OW;
        if (a==PH_AO && b==PH_IH) return ST_EN_OY;
    } else if (lang == LG_DE) {
        if (german_base) {
            if (a==PH_A && (b==PH_IH || b==PH_E)) return ST_DE_AI;
            if (a==PH_A && b==PH_UH) return ST_DE_AU;
            if (a==PH_AO && (b==PH_UJ || b==PH_IH || b==PH_ER)) return ST_DE_OY;
        }
        if (a==PH_A && b==PH_I) return ST_DE_AI;
        if (a==PH_A && b==PH_U) return ST_DE_AU;
        if ((a==PH_O && b==PH_I) || (a==PH_EH && b==PH_U)) return ST_DE_OY;
        if (a==PH_P && b==PH_F) return ST_DE_PF;
    }
    return -1;
}


static void speak_phone(jv_speak_score *score, speak_step step, double us,
                        int linked_ts, stop_timing timing)
{
    if (timing.burst_ms) {
        double closure = timing.closure_ms * (linked_ts ? .25 : 1.);
        double unit = us / (closure + timing.burst_ms + timing.aspiration_ms);
        speak_emit(score, step, unit * closure);
        step.sound.stage = STOP_BURST;
        speak_emit(score, step, unit * timing.burst_ms);
        if (timing.aspiration_ms) {
            step.sound.stage = STOP_ASPIRATION;
            speak_emit(score, step, unit * timing.aspiration_ms);
        }
    } else speak_emit(score, step, us);
    if (score->count) score->steps[score->count-1].sound.phone_end=1;
}

/* Primary stress is unambiguous when every other nucleus is a schwa.
 * With no lexical evidence, leave polysyllabic words unaccented. */
static int speak_accent(const uint8_t *phones, unsigned n, unsigned syllables)
{
    int candidate=-1, syllable=-1;
    for (unsigned i=0;i<n;++i) {
        if (!i || (phones[i]&SYB)) ++syllable;
        unsigned ph=phones[i]&63u;
        if (!ph_vowel(ph) || ph==PH_AX) continue;
        if (candidate>=0 && candidate!=syllable) return -1;
        candidate=syllable;
    }
    return syllables ? candidate : -1;
}

static void speak_finish_clause(jv_speak_score *score, unsigned first, unsigned last, char mark)
{
    if (first==last) return;
    double total=0, elapsed=0;
    double voiced_end=0;
    unsigned nucleus=first;
    for (unsigned i=first;i<last;++i) {
        const speak_step *s=&score->steps[i];
        if (!s->sound.pause) total+=s->us;
        if (ph_vowel(s->sound.phone)) { voiced_end=total; nucleus=i; }
    }
    if (!total) return;
    if (voiced_end) total=voiced_end;
    for (unsigned i=first;i<last;++i) {
        speak_step *s=&score->steps[i];
        if (s->sound.pause) continue;
        elapsed+=s->us;
        if (s->sound.literal) continue;
        double phase=fmin(1.,elapsed/total);
        double terminal=fmax(0.,(phase-.65)/.35);
        s->sound.pitch+=(float)(.55-1.05*phase+
            terminal*(mark=='?' ? 2.8 : mark==',' ? 1.3 : -1.4));
        if (ph_vowel(s->sound.phone) && s->sound.first==score->steps[nucleus].sound.first &&
            s->sound.syllable==score->steps[nucleus].sound.syllable) s->us*=1.18;
    }
}

jv_speak_score *jv_speak_prepare(const char *text, int language,
                                 const uint8_t *languages, const uint16_t *speeds, int model)
{
    if (!text || language<LG_ES || language>=LG_N || model<0 || model>=JV_VTRX_COUNT ||
        strlen(text)>=LYR_LEN) return NULL;
    jv_speak_score *score=calloc(1,sizeof *score);
    if (!score) return NULL;
    unsigned clause=0;
    unsigned first,last,melisma,at=0,previous=0,previous_phone=PH_SIL;
    unsigned sc01_group_percent=100;
    int have_word=0;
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
        int voice=jv_route_model(route,model);
        if (voice==JV_VTRX_VT06HF) voice=JV_VTRX_VT06;
        if ((uint8_t)text[first]==PHONE_GROUP) {
            word[0]=0;
            n=explicit_word(text+first,last-first,phones,spans,&syllables);
        } else {
            len=sy_norm_lang(lang,text+first,last-first,word,sizeof word);
            n=sy_resolve_word(lang,word,len,voice,phones,&syllables);
            lexeme=lex_lookup(lang,word,len);
        }
        if (!n) continue;
        speak_step step={0};
        jv_speak_event event={0};
        event.first=(uint16_t)first;
        event.last=(uint16_t)last;
        event.lang=(uint8_t)lang;
        event.route=have_word ? last_route : route;
        event.gain=1;
        event.phone_end=event.pause=1;
        char mark=0;
        for (unsigned i=previous;i<first;++i)
            if (strchr(",.!?",text[i])) mark=text[i];
        if (mark) {
            speak_finish_clause(score,clause,score->count,mark);
            clause=score->count;
        }
        unsigned gap=speak_gap(text,previous,first,!have_word,&step.fixed_us);
        step.global_rate=1;
        step.scale=1.;
        step.sound=event;
        if (gap || step.fixed_us) {
            speak_emit(score,step,gap);
            previous_phone=PH_SIL;
        }
        step.fixed_us=0;
        event.literal=(uint8_t)text[first]==PHONE_GROUP;
        event.phone_end=0;
        event.route=last_route=route;
        event.pause=0;
        event.lexeme=lexeme;
        event.ntel_spelling=sy_ntel_spelling(lang,word);
        event.syllables=(uint8_t)syllables;
        have_word=1;
        previous=last;
        step.global_rate=!speeds || !speeds[first];
        double word_rate=step.global_rate ? 1. : speeds[first]/100.0;
        if (n==1 && sc01_is_port_write(spans[0]) && voice==JV_VTRX_SV01) {
            if (text[first+1]!=SC01_HEX_CONTINUATION)
                sc01_group_percent=speak_word_percent(text,first);
            event.native=spans[0];
            event.phone=phones[0]&63u;
            double us=16.0*sc01_tick_length(event.native.first&63)*(1000000.0/SC01_CLOCK);
            step.sound=event;
            step.sound.phone_end=1;
            step.scale=word_rate*sc01_group_percent/100.;
            speak_emit(score,step,us);
            previous_phone=event.phone;
            continue;
        }
        step.scale=word_rate*speak_word_percent(text,first)/100.;
        int accent=speak_accent(phones,n,syllables), syllable=-1;
        const de_word *de = de_base_lookup(lang,lexeme,word,len);
        if (de && de->stress) accent=de->stress-1;
        if (lang==LG_RU && len) {
            const ru_word *entry=ru_lookup(word,len);
            if (entry && entry->stress && entry->vowels==syllables) accent=entry->stress-1;
        }
        double second_weight=0;
        int linked_ts=lang==LG_DE && previous_phone==PH_S && (phones[0]&63u)==PH_TS;
        uint32_t ich=sy_ich_mask(lang,word,phones,n,lexeme,voice);
        sing_t context={0};
        context.lexeme=lexeme;
        context.lex_syllable_count=context.wns=(uint8_t)syllables;
        context.jv_word_lang=(uint8_t)lang;
        context.ntel_spelling=event.ntel_spelling;
        unsigned start=0,end=0;
        for (unsigned i=0; i<n; ++i) {
            unsigned ph=phones[i]&63u, next=i+1<n ? phones[i+1]&63u : PH_SIL;
            if (ph>=PH_COUNT) continue;
            if (!i || (phones[i]&SYB)) ++syllable;
            if (i==end) {
                start=i;
                context.lex_syllable_index=(uint8_t)syllable;
                context.wsy=(uint8_t)(syllable+1);
                end=sy_word_syllable(&context,phones,spans,start,n,voice,event.literal);
            }
            if (i-start>=context.np) continue;
            event.position=context.i=(uint8_t)(i-start);
            event.nucleus=context.nu;
            event.syllable=(uint8_t)syllable;
            event.phone=(uint8_t)ph; event.stage=0; event.ich=0;
            event.native=spans[i];
            if (event.native.entry) {
                step.sound=event;
                speak_phone(score,step,native_weight(event.native)*1000.*NATIVE_FRAME_MS,0,(stop_timing){0});
                previous_phone=ph;
                continue;
            }
            unsigned key=speak_timing_key(lang,ph);
            if (lang==LG_RU && !spans[i].count) {
                if (ph==PH_L) key=ST_RU_L;
                if (ph==PH_AH) key=ST_RU_A_REDUCED;
                if (ph==PH_AX) key=ST_RU_SCHWA;
            }
            if (de) key=speak_de_vowel_key(ph, (de->long_vowel_mask >> i) & 1u, key);
            if (ph==PH_E && lexicon[lexeme].common.long_e) key=ST_DE_E_LONG;
            if (ich & (UINT32_C(1)<<i)) {
                event.ich=1;
                key=ST_DE_ICH;
            }
            // A recognized unstressed -er ending gets one vocalized R budget.
            if (lang==LG_DE && i+2==n && ph==PH_E && next==PH_RT &&
                len>3 && !strcmp(word+len-2,"er")) {
                key=ST_DE_R_VOC;
            }
            double weight=vt06_duration_us[key];
            if (second_weight) {
                weight=second_weight;
                second_weight=0;
            } else if (key==ST_DE_R_VOC && next==PH_RT) {
                second_weight=weight/3.;
                weight-=second_weight;
            } else if (i+1<n && !(phones[i+1]&SYB) && !native_model_repeat(spans[i+1])) {
                int pair=speak_pair_key(lang,ph,next,de!=NULL);
                if (pair>=0) {
                    double total=vt06_duration_us[pair];
                    weight=total*(pair==ST_DE_PF ? .45 : 2./3);
                    second_weight=total-weight;
                }
            }
            step.sound=event;
            double prominence=(!event.literal && ph_vowel(ph) && syllable==accent)
                ? (syllables>1 ? 1. : .45) : 0.;
            step.sound.pitch=(float)(.8*prominence);
            step.sound.gain=(float)(1.+.075*prominence);
            stop_timing timing = syllable_phone_timing(&context, lang, voice);
            speak_phone(score, step, weight*(1.+.12*prominence), linked_ts && !i, timing);
            previous_phone=event.phone;
        }
    }
    if (have_word) {
        unsigned end=(unsigned)strlen(text);
        char mark='.';
        for (unsigned i=previous;i<end;++i)
            if (strchr(",.!?",text[i])) mark=text[i];
        speak_finish_clause(score,clause,score->count,mark);
        speak_step pause={0};
        pause.scale=1.;
        pause.sound.route=last_route;
        pause.sound.gain=1;
        pause.sound.pause=pause.sound.phone_end=pause.global_rate=1;
        unsigned gap=speak_gap(text,previous,end,1,&pause.fixed_us);
        if (gap || pause.fixed_us) speak_emit(score,pause,gap);
    }
    if (score->failed) { jv_speak_free(score); return NULL; }
    return score;
}

static void speak_schedule(jv_speak_plan *plan, const jv_speak_score *score, double rate)
{
    plan->count=plan->index=plan->block=0;
    plan->rate=plan->scheduled_rate=rate;
    plan->stage_start=plan->stage_end=plan->subblock=0.;
    double clock=0;
    for (unsigned i=0;score && i<score->count;++i) {
        const speak_step *s=&score->steps[i];
        jv_speak_event *event=&plan->events[plan->count++];
        *event=s->sound;
        const double blocks_per_us=FS/(1000000.*CTL);
        double blocks=s->us*s->scale*blocks_per_us;
        unsigned minimum=event->native.entry ? event->native.count : 1;
        speak_duration d={fmax(minimum,s->fixed_us*blocks_per_us),0};
        if (s->global_rate) d.rate_blocks=blocks;
        else d.fixed_blocks=fmax(d.fixed_blocks,blocks);
        plan->durations[i]=d;
        clock+=speak_blocks(d,rate);
        event->end=(uint32_t)(clock+.5);
    }
}
