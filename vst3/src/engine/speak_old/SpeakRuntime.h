/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

void jv_speak_stop(jv_engine *e)
{
    if (!e->speak.count) return;
    jv_bind(e);
    e->speak.count=0;
    for (int k=1; k<=JV_MAX_VOICES; ++k) {
        if (!e->speak_voice[k] || trk[k].v[0].age!=e->speak.age) continue;
        jv_fade_replaced(e,k);
        trk[k].v[0].active=trk[k].v[0].gate=e->key_down[k]=0;
    }
}

int jv_speak_start(jv_engine *e, const char *text, int language,
                   const unsigned char *languages, const unsigned short *speeds,
                   double rate, int channel, int note, int velocity, int note_id)
{
    if (!e || !text || !isfinite(rate) || language<LG_ES || language>=LG_N) return 0;
    jv_speak_stop(e);
    jv_bind(e);
    rate=fmax(.1,fmin(6,rate));
    const int renderer=jv_vtrx_index(e->controls[JV_CTRL_VTRX]);
    speak_compile(&e->speak,text,languages,speeds,language,rate,
                  pow(2.0, 1.0-2.0*e->controls[JV_CTRL_TIGHT]));
    if (!e->speak.count) return 0;
    /* Existing MIDI allocation, envelopes, stereo carrier and modulation
     * remain the sound source. A phrase has one clock even in Unison. */
    for (int k=1; k<=JV_MAX_VOICES; ++k) {
        if (!trk[k].v[0].active) continue;
        jv_fade_replaced(e,k);
        trk[k].v[0].active=trk[k].v[0].gate=e->key_down[k]=0;
    }
    memset(e->external_keys,0,sizeof e->external_keys);
    e->speak_starting=1;
    jv_note_on(e,channel,note,velocity,0,note_id);
    e->speak_starting=0;
    e->speak.age=e->age;
    memset(e->external_keys,0,sizeof e->external_keys);
    int layers=0;
    for (int k=1; k<=JV_MAX_VOICES; ++k) {
        if (!trk[k].v[0].active || trk[k].v[0].age!=e->speak.age) continue;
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
        if(e->speak_voice[k] && trk[k].v[0].active && trk[k].v[0].age==e->speak.age) {
            available[k]=1;
            if(!source)source=k;
        }
    }
    if(!source)return;
    for(int i=0;i<count*layers;++i)
        for(int k=1;k<=JV_MAX_VOICES;++k)
            if(available[k] && trk[k].v[0].note==notes[i/layers]) {
                assigned[i]=k;
                available[k]=0;
                break;
            }
    int sub=0;
    if(e->controls[JV_CTRL_UNISON]>=.5 && e->controls[JV_CTRL_SUB]>=.5 && layers>1)
        sub=layers<4 ? 1:clamp(layers/2,1,8);
    for(int i=0;i<count*layers;++i) {
        int k=assigned[i];
        if(!k)for(int j=1;j<=JV_MAX_VOICES;++j)if(available[j]) {
            k=j;
            available[j]=0;
            break;
        }
        if(!k)for(int j=1;j<=JV_MAX_VOICES;++j)if(!trk[j].v[0].active) {
            k=j;
            jv_copy_voice(e,k,source);
            e->split_gain[k]=0;
            break;
        }
        if(!k)break;
        const unsigned pitch=notes[i/layers];
        voice_t *v=&trk[k].v[0];
        if(v->note!=pitch) {
            v->note=(uint8_t)pitch;
            v->pitch16=v->pitch_cur=v->gfrom=pitch*16;
            e->glide_from[k]=e->glide_now[k]=pitch;
            e->glide_elapsed[k]=e->glide_duration[k]=e->glide_base_duration[k]=0;
        }
        int layer=i%layers, is_sub=layer>=layers-sub;
        int group_size=is_sub ? sub:layers-sub;
        int position=is_sub ? layer-(layers-sub):layer;
        e->octave_offset[k]=is_sub ? -12:0;
        e->detune_position[k]=e->pan_position[k]=group_size<2 ? 0:2.f*position/(group_size-1)-1;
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

static void speak_clock(jv_engine *e)
{
    jv_speak_plan *plan=&e->speak;
    if (!plan->count) return;
    if (plan->block>=plan->events[plan->index].end) ++plan->index;
    if (plan->index==plan->count) {
        plan->count=0;
        for (int k=1; k<=JV_MAX_VOICES; ++k)
            if (e->speak_voice[k] && trk[k].v[0].age==plan->age) jv_release_slot(e,k);
        return;
    }
    const jv_speak_event *ev=&plan->events[plan->index];
    if (!plan->block || (plan->index && plan->block==plan->events[plan->index-1].end)) {
        for (int k=1; k<=JV_MAX_VOICES; ++k) {
            if (!e->speak_voice[k] || trk[k].v[0].age!=plan->age || !trk[k].v[0].active) continue;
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
            s->native[0]=ev->native;
            s->native_age=0;
            s->native_blocks=ev->end-(plan->index ? plan->events[plan->index-1].end : 0);
            s->ph[0]=ev->phone;
            s->ph[1]=ev->vowel;
            s->np=ev->vowel && ev->vowel!=ev->phone ? 2 : 1;
            s->nu=s->np-1;
            s->cd=s->np;
            s->i=s->tb=0;
            s->st=ev->stage;
            s->jv_word_lang=ev->lang;
            s->jv_speak_ich=ev->ich;
            s->lexeme=ev->lexeme;
            s->jv_soft_release=ev->soft_release;
            s->jv_consonant_unit=!ev->vowel;

        }
    }
    ++plan->block;
}
