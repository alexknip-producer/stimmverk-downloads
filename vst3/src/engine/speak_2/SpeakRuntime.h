/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

void jv_speak_stop(jv_engine *e)
{
    if (!e->speak.count) return;
    jv_bind(e);
    e->speak.count=e->speak.index=e->speak.block=0;
    for (int k=1; k<=JV_MAX_VOICES; ++k) {
        if (!e->speak_voice[k] || trk[k].voice.age!=e->speak.age) continue;
        jv_fade_replaced(e,k);
        trk[k].voice.active=trk[k].voice.gate=e->key_down[k]=0;
    }
}

int jv_speak_start(jv_engine *e, const char *text, int language,
                   const unsigned char *languages, const unsigned short *speeds,
                   double rate, int channel, int note, int velocity, int note_id)
{
    if (!e) return 0;
    int model=jv_vtrx_index(e->controls[JV_CTRL_VTRX]);
    jv_speak_score *score=jv_speak_prepare(text,language,languages,speeds,model);
    int result=jv_speak_play(e,score,e->controls[JV_CTRL_NEWSPEAK]<.5,rate,channel,note,velocity,note_id);
    jv_speak_free(score);
    return result;
}

int jv_speak_play(jv_engine *e, const jv_speak_score *score, int human, double rate,
                  int channel, int note, int velocity, int note_id)
{
    if (!e || !isfinite(rate)) return 0;
    jv_speak_stop(e);
    jv_bind(e);
    const int renderer=jv_vtrx_index(e->controls[JV_CTRL_VTRX]);
    speak_schedule(&e->speak,score,fmax(.1,fmin(6.,rate)));
    e->speak.event_base=0;
    e->speak_human=human;
    if (!e->speak.count) return 0;
    /* Existing MIDI allocation, envelopes, stereo carrier and modulation
     * remain the sound source. A phrase has one clock even in Unison. */
    for (int k=1; k<=JV_MAX_VOICES; ++k) {
        if (!trk[k].voice.active) continue;
        jv_fade_replaced(e,k);
        trk[k].voice.active=trk[k].voice.gate=e->key_down[k]=0;
    }
    memset(e->external_keys,0,sizeof e->external_keys);
    e->speak_starting=1;
    jv_note_on(e,channel,note,velocity,0,note_id);
    e->speak_starting=0;
    e->speak.age=e->age;
    e->speak_trigger_channel=channel;
    e->speak_trigger_note=note;
    e->speak_trigger_id=note_id;
    memset(e->external_keys,0,sizeof e->external_keys);
    int layers=0;
    for (int k=1; k<=JV_MAX_VOICES; ++k) {
        if (!trk[k].voice.active || trk[k].voice.age!=e->speak.age) continue;
        ++layers;
        e->speak_voice[k]=(uint8_t)(renderer+1);
        memset(&sing[k],0,sizeof sing[k]);
        memset(&sing_x[k],0,sizeof sing_x[k]);
        e->key_down[k]=0;
        e->glide_from[k]=e->glide_now[k]=note;
        e->glide_duration[k]=e->glide_base_duration[k]=0;
    }
    if (!layers) e->speak.count=0;
    return layers!=0;
}

/* A CH2 chord shares the current phoneme and envelope of this phrase.
 * Keep voices already at matching pitches, then reuse or clone a voice. */
void jv_speak_revoice(jv_engine *e, const unsigned char *notes, int count, int layers)
{
    if(!e->speak.count)return;
    jv_bind(e);
    count=clamp(count,0,JV_MAX_VOICES);
    layers=clamp(layers,1,count ? JV_MAX_VOICES/count : JV_MAX_VOICES);
    int assigned[JV_MAX_VOICES]={0}, available[JV_MAX_VOICES+1]={0};
    int source=0;
    for(int k=1;k<=JV_MAX_VOICES;++k) {
        if(e->speak_voice[k] && trk[k].voice.active && trk[k].voice.age==e->speak.age) {
            available[k]=1;
            if(!source)source=k;
        }
    }
    if(!source)return;
    const uint8_t base_model=e->unison_model[source].base_model;
    for(int i=0;i<count*layers;++i)
        for(int k=1;k<=JV_MAX_VOICES;++k)
            if(available[k] && trk[k].voice.note==notes[i/layers] &&
               (!base_model || e->unison_model[k].layer==i%layers)) {
                assigned[i]=k;
                available[k]=0;
                break;
            }
    int sub=0;
    if(e->controls[JV_CTRL_UNISON]>=.5 && e->controls[JV_CTRL_SUB]>=.5 && layers>1)
        sub=layers<4 ? 1:clamp(layers/2,1,8);
    for(int i=0;i<count*layers;++i) {
        int k=assigned[i];
        if(!k && base_model)for(int j=1;j<=JV_MAX_VOICES;++j)
            if(available[j] && e->unison_model[j].layer==i%layers) {
                k=j;available[j]=0;
                break;
            }
        if(!k)for(int j=1;j<=JV_MAX_VOICES;++j)if(available[j]) {
            k=j;
            available[j]=0;
            break;
        }
        if(!k)for(int j=1;j<=JV_MAX_VOICES;++j)if(!trk[j].voice.active) {
            k=j;
            jv_copy_voice(e,k,source);
            e->split_gain[k]=0;
            break;
        }
        if(!k)break;
        const unsigned pitch=notes[i/layers];
        voice_t *v=&trk[k].voice;
        if(v->note!=pitch) {
            v->note=(uint8_t)pitch;
            e->glide_from[k]=e->glide_now[k]=pitch;
            e->glide_elapsed[k]=e->glide_duration[k]=e->glide_base_duration[k]=0;
        }
        int layer=i%layers;
        e->unison_model[k].layer=(uint8_t)layer;
        jv_spread_layers(e,k,layer,layers,sub);
        e->unison_voice_gain[k]=fmaxf(.25118864f,1.f/sqrtf((float)layers));
        e->split_muted[k]=0;
    }
    for(int k=1;k<=JV_MAX_VOICES;++k)if(available[k]) {
        e->split_muted[k]=1;
        if(!e->speak.block)e->split_gain[k]=0;
    }
}

int jv_speak_span(jv_engine *e, unsigned *first, unsigned *last, unsigned *language)
{
    if (!e->speak.count) return 0;
    const jv_speak_event *ev=&e->speak.events[e->speak.index];
    *first=ev->first; *last=ev->last; *language=ev->lang;
    return ev->pause ? -1 : 1;
}

int jv_speak_at_line_end(const jv_engine *e)
{
    const jv_speak_plan *p=&e->speak;
    return p->count && p->index+1==p->count && p->block==p->events[p->index].end;
}

/* Keep the held trigger, oscillator phases and CH2 voicing across the line break. */
void jv_speak_continue(jv_engine *e, const jv_speak_score *score, double rate)
{
    if (!jv_speak_at_line_end(e)) return;
    if (!score || !score->count) {
        jv_speak_stop(e);
        return;
    }
    e->speak.event_base+=e->speak.count;
    speak_schedule(&e->speak,score,rate);
}

/* Chip commands can span closure, burst and aspiration. Refresh deadlines
 * only through the end of this phone, even under dense host automation. */
static void speak_time_phone(jv_speak_plan *p)
{
    double clock=p->stage_start;
    for (unsigned i=p->index;i<p->count;++i) {
        jv_speak_event *ev=&p->events[i];
        clock+=speak_blocks(p->durations[i],p->rate);
        ev->end=(uint32_t)(clock+.5);
        if (i==p->index) p->stage_end=clock;
        if (ev->phone_end) break;
    }
    p->scheduled_rate=p->rate;
}

/* Keep the fraction already spoken, including position within a weighted
 * native repeat. Retain sub-block precision across direction changes. */
static void speak_retime(jv_engine *e, unsigned start)
{
    jv_speak_plan *p=&e->speak;
    const jv_speak_event *ev=&p->events[p->index];
    unsigned before=ev->end-start;
    speak_time_phone(p);
    unsigned after=ev->end-start;
    if (after==before) return;
    unsigned age=p->block-start;
    native_interval from={0,0,before}, to={0,0,after};
    if (ev->native.entry) {
        from=native_interval_at(ev->native,before,age);
        to=native_find_interval(ev->native,after,UINT32_MAX,from.index);
    }
    double mapped=to.start+(age-from.start+p->subblock)*to.blocks/from.blocks;
    age=(unsigned)mapped;
    p->subblock=mapped-age;
    p->block=start+age;
    if (ev->native.entry) {
        for (int k=1;k<=JV_MAX_VOICES;++k) {
            if (!e->speak_voice[k] || trk[k].voice.age!=p->age) continue;
            sing[k].native_age=age;
            sing[k].native_blocks=after;
        }
    }
}

/* Load the same onset, nucleus and coda that the note-driven articulator
 * sees. A plosive can occupy several clock events but only one phone slot. */
static void speak_load_syllable(sing_t *s, const jv_speak_plan *plan)
{
    unsigned n=0;
    s->ich_mask=0;
    for (unsigned i=plan->index;i<plan->count && n<SY_N;++i) {
        const jv_speak_event *ev=&plan->events[i];
        if (ev->pause || (i!=plan->index && !ev->position && !ev->stage)) break;
        if (ev->stage) continue;
        if (ev->ich) s->ich_mask|=(uint16_t)(1u<<n);
        s->ph[n]=ev->phone;
        s->native[n++]=ev->native;
    }
    s->fast=0; /* SPEAK events contain just this syllable. */
    s->np=(uint8_t)n;
    s->nu=plan->events[plan->index].nucleus;
    s->cd=s->nu+1;
    s->jv_consonant_unit=!ph_vowel(s->ph[s->nu]);
}

static void speak_clock(jv_engine *e)
{
    jv_speak_plan *plan=&e->speak;
    if (!plan->count) return;
    int onset=plan->block==0;
    if (plan->block>=plan->events[plan->index].end) {
        plan->stage_start=plan->stage_end;
        ++plan->index;
        onset=1;
    }
    if (plan->index==plan->count) {
        plan->count=0;
        for (int k=1; k<=JV_MAX_VOICES; ++k)
            if (e->speak_voice[k] && trk[k].voice.age==plan->age) jv_release_slot(e,k);
        return;
    }
    const jv_speak_event *ev=&plan->events[plan->index];
    unsigned start=plan->index ? plan->events[plan->index-1].end : 0;
    if (onset) {
        plan->subblock=0;
        speak_time_phone(plan);
        for (int k=1; k<=JV_MAX_VOICES; ++k) {
            if (!e->speak_voice[k] || trk[k].voice.age!=plan->age || !trk[k].voice.active) continue;
            sing_t *s=&sing[k];
            s->route=ev->route;
            e->speak_pause[k]=ev->pause;
            if (ev->pause) {
                if (!plan->block) {
                    e->split_gain[k]=0;
                    s->jv_word_lang=ev->lang;
                }
                continue;
            }
            s->repeat_index=0;
            s->native_age=0;
            s->native_blocks=ev->end-start;
            s->i=ev->position;
            s->st=ev->stage;
            s->tb=0;
            s->jv_word_lang=ev->lang;
            s->lexeme=ev->lexeme;
            s->ntel_spelling=ev->ntel_spelling;
            s->lex_syllable_index=ev->syllable;
            s->wsy=ev->syllable+1;
            s->lex_syllable_count=s->wns=ev->syllables;
            if (!s->i && !s->st) speak_load_syllable(s,plan);
            s->cdon=s->i>=s->cd;
        }
    } else if (plan->rate!=plan->scheduled_rate) {
        speak_retime(e,start);
    }
    float t=(float)(plan->block-start+1)/(ev->end-start);
    t=t*t*(3-2*t);
    float pitch=plan->index ? plan->events[plan->index-1].pitch : 0;
    float gain=plan->index ? plan->events[plan->index-1].gain : 1;
    e->speak_pitch=e->speak_human && !ev->literal ? pitch+t*(ev->pitch-pitch) : 0;
    e->speak_gain=ev->literal ? 1 : gain+t*(ev->gain-gain);
    ++plan->block;
}
