/* SPDX-License-Identifier: GPL-3.0-only */
#include <stddef.h>
#include "VoiceEngine.h"
#include "LyricRouting.h"
#include "ott_dsp.h"
#include "engine/EnginePlatform.h"
#include "engine/VoiceSlot.h"
#include "engine/Dsp.h"
#include "engine/Formant.h"
#include "engine/Vt06HfEq.h"
#include "engine/Votrax.h"
#include "engine/Sc02.h"
#include "engine/PhonemeEdit.h"
#include "engine/speak_2/SpeakPlan.h"
#include "engine/EngineState.h"
_Static_assert(JV_SAMPLE_RATE == 44100, "VT06HF EQ is calibrated at 44.1 kHz");
enum { JV_DECLICK_FRAMES = 132, JV_ONSET_FRAMES = 88, JV_TAIL_FRAMES = 176, JV_SPEAK_FADE = 308 }; /* 3 ms correction, 2 ms onset, 4 ms replacement fade at 44.1 kHz. */

/* Post-Edge output trims for both MIDI and SPEAK, in menu order:
 * 0, -1, -2, -4.5, +5 dB. SV02 retains its additional 2 dB lift.
 * HF's shared stereo bus applies EQ and restores its internal attenuation.
 * These gains follow each renderer's saturation. */
static const float jv_renderer_gain[JV_VTRX_COUNT] = {
    [JV_VTRX_OFF] = 1.0f,
    [JV_VTRX_VT06] = .89125094f,
    [JV_VTRX_VT06HF] = .7943282347f,
    [JV_VTRX_SV01] = .59566214f,
    [JV_VTRX_SV02] = 1.77827941f,
};

/* Low Edge: a one-pole, 350 Hz low shelf, plus up to -3 dB overall.
 * The input and filter state may use the renderer's native sample scale. */
static inline float jv_edge_soft_low(float input,float *state,float amount)
{
    *state+=.04864f*(input-*state);
    return (input-.29205422f*amount*(*state))*(1-.29205422f*amount);
}

/* Cheap, smooth soft clip applied to a complete voice, before summing voices.
 * At full amount the small-signal gain stays at unity, without makeup gain. */
static inline float jv_edge_clipped(float input,float amount)
{
    float drive=1+7*amount, x=jv_mod_clamp(input*drive,-3,3), x2=x*x;
    return (x*(27+x2))/(drive*(27+9*x2));
}
static inline float jv_edge_soft_clip(float input,float amount)
{
    return amount <= 0 ? input : input + amount * (jv_edge_clipped(input,amount) - input);
}

/* HF's two bus shelves boost the top octave by 48 dB. Band-limit only
 * the nonlinear correction there. The original wideband path stays dry. */
static inline float jv_edge_drive(float sample, float mix, float *hf_residual)
{
    float input = sample * (1.f / 268435456.f);
    float amount = mix * .76f;
    if (!hf_residual) return jv_edge_soft_clip(input, amount) * 268435456.f;
    float correction = jv_edge_clipped(input, amount) - input;
    /* Two 3.2 kHz poles at the engine's fixed 44.1 kHz sample rate. */
    hf_residual[0] += .366f * (correction - hf_residual[0]);
    hf_residual[1] += .366f * (hf_residual[0] - hf_residual[1]);
    return sample + (amount * hf_residual[1]) * 268435456.f;
}

/* Gentle post-clip presence shelf, about +1.5 dB above 1.8 kHz at full. */
static inline float jv_edge_high_presence(float input,float *state,float amount)
{
    *state+=.2262f*(input-*state);
    return input+.1885f*amount*(input-*state);
}

/* Reduce only frication noise during rapid retuning; restore it in about
 * 10 ms once the resonator stops moving. The voiced signal is untouched. */
static inline float jv_fric_transition(float previous,int frequency_delta,int bandwidth_delta)
{
    float movement=(float)(abs(frequency_delta)+abs(bandwidth_delta)/2);
    float depth=jv_mod_clamp((movement-200)/1200,0,1);
    float target=1-.65f*depth;
    float next=target<previous ? target:previous+.15f*(target-previous);
    return next>.9999f ? 1:next;
}
/* Count and Choir affect allocation/scheduling, so their modulation is shared
 * and sampled from the newest active voice once per control block. */
static inline double jv_dynamic_control(const jv_engine *e,int id)
{
    int index=id==JV_CTRL_VOICES ? 0:1;
    return jv_mod_clamp((float)e->controls[id]+(e->route_count ? e->matrix_global_offsets[index]:0),0,1);
}

/* Up to 64 voices plus short replacement tails. Track zero is the lyric cursor.
 * No shared mutable DSP state survives jv_bind: different plugin instances may
 * render concurrently on different host threads. Rendering uses 44.1 kHz / 64 frames. */
void jv_reset(jv_engine *e)
{
    float output_nyquist = e->output_nyquist;
    uint32_t seed=e->noise_seed ? e->noise_seed : 0x2545F491;
    ott_dsp_t *squash_left=e->squash_left,*squash_right=e->squash_right;
    memset(e, 0, sizeof *e);e->noise_seed=seed;e->squash_left=squash_left;e->squash_right=squash_right;
    e->output_nyquist = output_nyquist;
    for(int i=0;i<JV_STEAL_FRAMES;++i){
        float t=(float)i/(JV_STEAL_FRAMES-1);
        e->steal_window[i]=(1-t)*(1-t)*(1+2*t);
        /* Continue the last slope briefly; damp it over six native samples. */
        e->steal_slope_window[i]=e->steal_window[i]*(i+1)*expf(-i/6.f);
    }
    jv_mod_defaults(&e->modulation);e->mod_tempo=120;
    for(int i=0;i<16;++i)e->expression[i]=1;
    ott_dsp_reset(squash_left);ott_dsp_reset(squash_right);
    jv_bind(e);
    e->noise = (int32_t)seed;
    for(int k=0;k<NTRK;++k){e->grain[k].phase=seed^(0x9e3779b9u*(uint32_t)(k+1));for(int j=0;j<3;++j)e->formant_wet[k][j]=32768;}
    e->controls[JV_CTRL_DIVIDE]=.5;
    e->controls[JV_CTRL_HISS]=.5; /* Hiss: neutral pitch. */
    e->controls[JV_CTRL_BUZZ]=.5; /* Edge: previous maximum is now the centre. */
    e->controls[JV_CTRL_VOICES]=7.0/63; /* eight poly voices until plugin parameters are applied */
    e->controls[JV_CTRL_SHIFT]=14.0/24; /* Shift: +2 semitones. */
    e->controls[JV_CTRL_RELEASE]=.37628749457997646; /* Release: 32 ms. */
    e->controls[JV_CTRL_PITCH_BEND_RANGE]=1.0/12; /* Pitch bend remains +/-2 semitones by default. */
    e->controls[JV_CTRL_MASTER_VOLUME]=60.0/72; /* Master Volume: 0 dB. */
    e->controls[JV_CTRL_FORMANT_TRACK]=.25; /* Track: 25%. */
    e->controls[JV_CTRL_MOD_DEPTH]=.25; /* Wheel fully up: +/-25 cents by default, +/-100 maximum. */
    e->controls[JV_CTRL_MOD_RATE]=49.0/119; /* 5 Hz sine LFO. */
    e->controls[JV_CTRL_PHONEME_GLIDE]=.5; /* Phoneme Glide: native transition times at centre. */
    e->controls[JV_CTRL_ZERFALL]=.5; /* Zerfall: centre leaves formants unchanged. */
    e->controls[JV_CTRL_SMEAR]=.5; /* Smear centre leaves each vowel unchanged. */
    e->master_gain=e->mix_gain=.7f;e->global_mod_level=1;
    e->external_gain=1;
    e->osc_gain=e->osc_gain_target=1;
    e->vs6_osc_gain=e->vs6_osc_gain_target=.50118723f; /* -6 dB */
    for (int k = 0; k < NTRK; ++k) {
        trk[k].settings = (voice_settings){
            .language = LG_EN, .articulation = 127, .shift = 2, .buzz = 127, .breath = 6,
            .resonance = 72, .consonant_duration = 64
        };
    }
}
jv_engine *jv_create(void)
{
    jv_find_voice_data();
    (void)jv_dictionaries(); /* Load once, before rendering starts. */
    jv_engine *e = calloc(1, sizeof *e);
    if(e){e->squash_left=ott_dsp_new(FS);e->squash_right=ott_dsp_new(FS);
        if(!e->squash_left || !e->squash_right){ott_dsp_free(e->squash_left);ott_dsp_free(e->squash_right);free(e);return NULL;}
        jv_output_rate(e, FS);
        jv_reset(e);}
    return e;
}
void jv_destroy(jv_engine *e)
{
    if (!e) return;
    if (jv_control_values == e->controls) jv_control_values = NULL;
    ott_dsp_free(e->squash_left);
    ott_dsp_free(e->squash_right);
    free(e);
}
void jv_output_rate(jv_engine *e, double hz)
{
    e->output_nyquist = (float)(.5 * fmin(hz, FS));
}

void jv_seed(jv_engine *e,unsigned seed){e->noise_seed=seed ? seed:1;jv_bind(e);e->noise=(int32_t)e->noise_seed;}
void jv_bend(jv_engine *e,int ch,double v){if(ch>=0 && ch<16 && isfinite(v))e->bend_target[ch]=v<-1 ? -1:v>1 ? 1:v;}
void jv_mod_wheel(jv_engine *e,int ch,double v){if(ch>=0 && ch<16 && isfinite(v))e->mod_target[ch]=v<0 ? 0:v>1 ? 1:v;}
static uint32_t smooth_osc_gain(float *gain,float target) {
    if(*gain!=target) {
        *gain+=.25f*(target-*gain);
        if(fabsf(*gain-target)<1.e-5f)*gain=target;
    }
    return (uint32_t)lroundf(32768 * *gain);
}

void jv_mod_configure(jv_engine *e,const jv_mod_config *c){
    if(!e || !c)return;e->modulation=*c;e->route_count=0;
    float db=isfinite(c->osc_gain_db) ? jv_mod_clamp(c->osc_gain_db,-12,12) : 0;
    e->osc_gain_target=powf(10.f,db*.05f);
    e->vs6_osc_gain_target=powf(10.f,(float)jv_osc_gain_db(JV_VTRX_VT06,(db+12)/24.)*.05f);
    e->gain_route_count=0;
    for (int i=0; i<JV_MOD_SLOTS; ++i) {
        const jv_mod_slot *slot = &c->slots[i];
        if (slot->source<=0 || slot->source>=JV_MS_COUNT || slot->destination<=0 || slot->amount==0) continue;
        e->routes[e->route_count++] = (uint8_t)i;
        int lfo = slot->destination-(JV_CONTROL_COUNT+2);
        if (lfo>=0 && lfo<JV_MOD_LFOS) e->gain_routes[e->gain_route_count++] = (uint8_t)i;
    }
    if(!e->route_count){jv_restore_voice_settings(e);memset(e->matrix_parameter_offsets,0,sizeof e->matrix_parameter_offsets);memset(e->matrix_global_offsets,0,sizeof e->matrix_global_offsets);memset(e->matrix_global_sources,0,sizeof e->matrix_global_sources);}
}
void jv_mod_tempo(jv_engine *e,double bpm){if(e && isfinite(bpm) && bpm>0)e->mod_tempo=bpm;}
void jv_mod_expression(jv_engine *e,int ch,double v){if(e && ch>=0 && ch<16 && isfinite(v))e->expression[ch]=fmax(0,fmin(1,v));}
void jv_mod_aftertouch(jv_engine *e,int ch,double v){if(e && ch>=0 && ch<16 && isfinite(v))e->aftertouch[ch]=fmax(0,fmin(1,v));}
void jv_mod_poly_pressure(jv_engine *e,int ch,int pitch,int id,double v){
    if(!e || ch<0 || ch>=16 || pitch<0 || pitch>127 || !isfinite(v))return;
    jv_bind(e);for(int k=1;k<=JV_MAX_VOICES;++k)if(trk[k].voice.active && trk[k].voice.note==pitch && trk[k].midi_channel==ch && (id<0 || e->ids[k]==id))e->poly_pressure[k]=(float)fmax(0,fmin(1,v));
}
/* Move the audible state to a primary or reserve slot. A delayed Choir voice
 * starts at its audible phoneme. The pending event queue belongs to its primary
 * slot. Callers set key ownership, fade length and release delay for the move. */
static void jv_copy_voice(jv_engine *e,int dest,int source)
{
    trk[dest]=trk[source];
    if (dest>e->last_slot) e->last_slot=dest;
    e->rendered[dest]=e->rendered[source];
    e->voice_end[dest]=(struct jv_voice_end){0}; /* a clone has no previous bus contribution */
    /* Cold chip renderers initialize their entire channel on first use. */
    for (int ch = 0; ch < 2; ++ch) {
        if (e->votrax[source][ch].profile)
            e->votrax[dest][ch] = e->votrax[source][ch];
        else
            e->votrax[dest][ch].profile = 0;
        if (e->sv02[source][ch].initialized)
            e->sv02[dest][ch] = e->sv02[source][ch];
        else
            e->sv02[dest][ch].initialized = 0;
    }
    e->ids[dest]=e->ids[source];e->key_down[dest]=e->key_down[source];
    e->split_muted[dest]=e->split_muted[source];e->split_gain[dest]=e->split_gain[source];
    memcpy(lyr_txt[dest],lyr_txt[source],sizeof lyr_txt[dest]);lyr_gen[dest]=lyr_gen[source];
    memcpy(e->lyric_languages[dest],e->lyric_languages[source],sizeof e->lyric_languages[dest]);
    memcpy(e->lyric_speeds[dest],e->lyric_speeds[source],sizeof e->lyric_speeds[dest]);
    sing[dest]=sing[source];sing_x[dest]=sing_x[source];sing_io[dest]=sing_io[source];
    if(source<=JV_MAX_VOICES && jv_dynamic_control(e,JV_CTRL_CHOIR)>0 && e->choir[source].initialized && e->choir[source].age==trk[source].voice.age){
        sing[dest]=e->choir[source].audible;sing_x[dest]=e->choir[source].smooth;}
    sing_w[dest]=sing_w[source];
    e->right_history[dest]=e->right_history[source];
    e->grain[dest]=e->grain[source];e->divide[dest]=e->divide[source];e->envelope[dest]=e->envelope[source];
    e->zerfall_smooth[dest]=e->zerfall_smooth[source];
    memcpy(e->choir_timbre[dest],e->choir_timbre[source],sizeof e->choir_timbre[dest]);
    e->choir_timbre_amount[dest]=e->choir_timbre_amount[source];
    e->carrier_shape[dest]=e->carrier_shape[source];e->pwm_smooth[dest]=e->pwm_smooth[source];e->hiss_smooth[dest]=e->hiss_smooth[source];
    memcpy(e->edge_low_state[dest],e->edge_low_state[source],sizeof e->edge_low_state[dest]);
    memcpy(e->edge_presence_state[dest],e->edge_presence_state[source],sizeof e->edge_presence_state[dest]);
    e->edge_low_mix[dest]=e->edge_low_mix[source];e->edge_clip_mix[dest]=e->edge_clip_mix[source];
    e->fric_freq[dest]=e->fric_freq[source];e->fric_bandwidth[dest]=e->fric_bandwidth[source];e->fric_noise_level[dest]=e->fric_noise_level[source];
    memcpy(e->formant_wet[dest],e->formant_wet[source],sizeof e->formant_wet[dest]);
    e->unison_voice_gain[dest]=e->unison_voice_gain[source];
    e->unison_layers[dest]=e->unison_layers[source];
    e->unison_model[dest]=e->unison_model[source];
    e->onset_frames[dest]=e->onset_frames[source];e->onset_length[dest]=e->onset_length[source];
    e->release_level[dest]=e->release_level[source];e->drain_blocks[dest]=e->drain_blocks[source];
    e->detune_position[dest]=e->detune_position[source];e->pan_position[dest]=e->pan_position[source];e->pan_current[dest]=e->pan_current[source];
    e->formant_offset16[dest]=e->formant_offset16[source];e->octave_offset[dest]=e->octave_offset[source];
    e->glide_from[dest]=e->glide_from[source];e->glide_now[dest]=e->glide_now[source];
    e->glide_elapsed[dest]=e->glide_elapsed[source];e->glide_duration[dest]=e->glide_duration[source];
    e->glide_base_duration[dest]=e->glide_base_duration[source];
    e->mod_offset[dest]=e->mod_offset[source];memcpy(e->matrix_parameter_offsets[dest],e->matrix_parameter_offsets[source],sizeof e->matrix_parameter_offsets[dest]);
    e->lfo3_track_smooth[dest]=e->lfo3_track_smooth[source];
    e->ring_depth_current[dest]=e->ring_depth_current[source];e->ring_held[dest]=e->ring_held[source];e->ring_rng[dest]=e->ring_rng[source];
    e->mod_voice[dest]=e->mod_voice[source];
    e->mod_pitch[dest]=e->mod_pitch[source];e->voice_mod_phase[dest]=e->voice_mod_phase[source];
    e->mod_level_current[dest]=e->mod_level_current[source];
    e->poly_pressure[dest]=e->poly_pressure[source];
    e->speak_voice[dest]=e->speak_voice[source];
    e->speak_pause[dest]=e->speak_pause[source];
}
static void jv_move_voice(jv_engine *e,int dest,int source)
{
    jv_copy_voice(e,dest,source);
    e->voice_end[dest]=e->voice_end[source];
}
/* A full reserve can cut several tails on the same sample. Sum only their
 * missing contributions; the remaining voices and shared EQ keep running. */
static void jv_fade_stolen_output(jv_engine *e,int slot)
{
    const struct jv_voice_end *end=&e->voice_end[slot];
    if(!end->bus)return;
    struct jv_steal_fade *fade=&e->steal_fades[end->bus-1];
    struct jv_stereo last=end->samples[1], prev=end->samples[0];
    fade->level[0].l+=last.l;
    fade->level[0].r+=last.r;
    fade->slope[0].l+=last.l-prev.l;
    fade->slope[0].r+=last.r-prev.r;
    fade->blocks=JV_STEAL_BLOCKS;
}
static int jv_mix_stolen_output(jv_engine *e,enum jv_mix_bus bus,float *left,float *right)
{
    struct jv_steal_fade *fade=&e->steal_fades[bus];
    if(!fade->blocks)return 0;
    /* One group per native block; consecutive steals can overlap for 3 ms. */
    for(int b=JV_STEAL_BLOCKS-1;b>=0;--b){
        struct jv_stereo level=fade->level[b], slope=fade->slope[b];
        if(level.l || level.r || slope.l || slope.r){
            int offset=b*CTL;
            for(int i=0;i<CTL && offset+i<JV_STEAL_FRAMES;++i){
                float w=e->steal_window[offset+i], s=e->steal_slope_window[offset+i];
                left[i]+=level.l*w+slope.l*s;
                right[i]+=level.r*w+slope.r*s;
            }
        }
        if(b){fade->level[b]=fade->level[b-1];fade->slope[b]=fade->slope[b-1];}
    }
    fade->level[0]=fade->slope[0]=(struct jv_stereo){0};
    --fade->blocks;
    return 1;
}
/* Secondary slots are shared between short replacement fades and full
 * release tails. Never overwrite a full release just to create a fade. */
static void jv_fade_replaced(jv_engine *e,int source)
{
    if(!trk[source].voice.active)return;
    int tail=source+JV_MAX_VOICES;
    if(trk[tail].voice.active){
        for(int k=JV_MAX_VOICES+1;k<NTRK;++k)if(!trk[k].voice.active){tail=k;break;}
        if(trk[tail].voice.active){
            if(!e->voice_end[source].bus)return;
            if(!e->tail_frames[tail]){jv_fade_stolen_output(e,source);return;}
            jv_fade_stolen_output(e,tail);
        }
    }
    jv_move_voice(e,tail,source);e->key_down[tail]=0;e->tail_frames[tail]=e->speak_voice[source] ? JV_SPEAK_FADE:JV_TAIL_FRAMES;
    e->choir_release_blocks[tail]=0;
}
/* Choir can keep the audio gate open after a note stops owning its layers. */
static int jv_note_is_held(jv_engine *e,int k)
{
    return trk[k].voice.active && trk[k].voice.gate && !e->choir_release_blocks[k];
}
/* Move a released voice into the reserve; only an exhausted reserve requires
 * replacing an older/quiet tail. No allocations occur on the audio thread. */
static void jv_preserve_release(jv_engine *e,int source)
{
    if(!trk[source].voice.active || jv_note_is_held(e,source))return;
    int tail=0;
    for(int k=JV_MAX_VOICES+1;k<NTRK;++k){
        if(!trk[k].voice.active){tail=k;break;}
        if(!tail || e->envelope[k]<e->envelope[tail] ||
           (e->envelope[k]==e->envelope[tail] && trk[k].voice.age<trk[tail].voice.age))tail=k;
    }
    if(!tail)return;
    if(trk[tail].voice.active){
        /* Same-sample chord redistribution can release a layer before its
         * first render. It must not evict an audible tail for a silent release. */
        if(!e->voice_end[source].bus && !trk[source].voice.gate){
            trk[source].voice.active=0;e->key_down[source]=0;
            return;
        }
        jv_fade_stolen_output(e,tail);
    }
    jv_move_voice(e,tail,source);e->key_down[tail]=0;e->tail_frames[tail]=0;
    e->choir_release_blocks[tail]=e->choir_release_blocks[source];
    e->choir_release_blocks[source]=0;
    trk[source].voice.active=0;e->key_down[source]=0;
}
/* One physical note can have many internal unison layers. The external
 * input keeps a small key ledger so last-note priority survives note-off. */
static void jv_ext_key_add(jv_engine *e,int channel,int note,int velocity,int id,uint32_t age)
{
    int slot=-1;uint32_t oldest=UINT32_MAX;
    for(int i=0;i<128;++i){if(!e->external_keys[i].age){slot=i;break;}
        if(e->external_keys[i].age<oldest){oldest=e->external_keys[i].age;slot=i;}}
    if(slot>=0){struct jv_mono_key *key=&e->external_keys[slot];key->age=age;key->id=id;
        key->channel=(uint8_t)channel;key->note=(uint8_t)note;key->velocity=(uint8_t)velocity;}
}
static int jv_ext_latest_key(jv_engine *e)
{
    int latest=-1;for(int i=0;i<128;++i)if(e->external_keys[i].age &&
        (latest<0 || e->external_keys[i].age>e->external_keys[latest].age))latest=i;
    return latest;
}
static int jv_ext_voice(void)
{
    int latest=0;for(int k=1;k<=JV_MAX_VOICES;++k)if(trk[k].voice.active &&
        (!latest || (trk[k].voice.gate && !trk[latest].voice.gate) ||
         (trk[k].voice.gate==trk[latest].voice.gate && trk[k].voice.age>trk[latest].voice.age)))latest=k;
    return latest;
}
static void jv_ext_enter(jv_engine *e)
{
    memset(e->external_keys,0,sizeof e->external_keys);
    int keep=jv_ext_voice(),changed=0;
    for(int k=1;k<=JV_MAX_VOICES;++k){voice_t *v=&trk[k].voice;if(!v->active)continue;
        if(e->key_down[k]){int found=0;for(int i=0;i<128;++i)if(e->external_keys[i].age==v->age){found=1;break;}
            if(!found)jv_ext_key_add(e,trk[k].midi_channel&15,v->note,v->vel,e->ids[k],v->age);}
        if(k!=keep){v->active=v->gate=0;e->key_down[k]=0;changed=1;}
    }
    /* Old replacement tails must not turn into extra external carriers. */
    for(int k=JV_MAX_VOICES+1;k<NTRK;++k)if(trk[k].voice.active){trk[k].voice.active=0;e->tail_frames[k]=0;changed=1;}
    /* Keep the sole external voice in the first slot so any Count setting
     * is safe when switching back to the internal synthesizer. */
    if(keep>1){
        jv_move_voice(e,1,keep);e->choir_release_blocks[1]=e->choir_release_blocks[keep];
        e->choir_release_blocks[keep]=0;trk[keep].voice.active=trk[keep].voice.gate=0;e->key_down[keep]=0;keep=1;
    }
    if(keep){
        if(e->unison_voice_gain[keep]!=1 || e->formant_offset16[keep] || e->octave_offset[keep])changed=1;
        e->unison_voice_gain[keep]=1;
        e->unison_model[keep]=(struct jv_unison_voice){0};
        e->unison_layers[keep]=1;e->formant_offset16[keep]=0;e->octave_offset[keep]=0;
        e->detune_position[keep]=e->pan_position[keep]=0;
    }
    if(changed)e->declick_pending=1;
}
void jv_set_old_attack_sv02(jv_engine *e, int enabled)
{
    e->old_attack_sv02 = enabled != 0;
}

static void set_voice_control(voice_settings *settings, int id, double value)
{
    int raw = (int)(127 * value + .5);
    switch (id) {
    case JV_CTRL_SPEECH_RATE:
        settings->consonant_duration = raw < 32 ? 6 + (raw * 58 + 16) / 32
                                                : 64 + (raw - 32) * 320 / 95;
        break;
    case JV_CTRL_SHIFT: settings->shift = (int)floor(value * 24 - 12 + .5); break;
    case JV_CTRL_RESONANCE: settings->resonance = raw; break;
    case JV_CTRL_BREATH: settings->breath = raw; break;
    case JV_CTRL_BUZZ: settings->buzz = (int)(fmin(1., value * 2) * 127 + .5); break;
    case JV_CTRL_ARTIC: settings->articulation = raw; break;
    }
}

/* Repeat allocation policy at host boundaries: notes and modulated Count
 * can change the set of occupied slots without a panel parameter change. */
void jv_enforce_voice_policy(jv_engine *e,int index)
{
    int last=e->last_slot<JV_MAX_VOICES ? e->last_slot : JV_MAX_VOICES;
    if (index==JV_CTRL_VOICES && e->controls[JV_CTRL_EXT_INPUT]<.5 &&
        !(e->controls[JV_CTRL_UNISON]>=.5 && e->controls[JV_CTRL_UNISON3]>=.5)) {
        int cap=1+(int)(e->controls[index]*63+.5);
        if(e->controls[JV_CTRL_UNISON]>=.5 && e->controls[JV_CTRL_SUB]>=.5 && cap<4) ++cap;
        if (cap>=last) return;
        jv_bind(e);
        for (int k=cap+1; k<=last; ++k) {
            jv_fade_replaced(e,k);
            trk[k].voice.active=trk[k].voice.gate=0;
        }
    }
    if (index==JV_CTRL_MONO && e->controls[index]>=.5 && last>1) {
        jv_bind(e);
        uint32_t newest=0;
        for(int k=1;k<=last;++k)if(trk[k].voice.active && trk[k].voice.age>newest)newest=trk[k].voice.age;
        for(int k=1;k<=last;++k)if(trk[k].voice.active && trk[k].voice.age!=newest){jv_fade_replaced(e,k);trk[k].voice.active=trk[k].voice.gate=0;}
    }
}

void jv_restore_voice_settings(jv_engine *e)
{
    if(!e->settings_modulated)return;
    for(int k=1;k<NTRK;++k) {
        if(!e->tracks[k].voice.active)continue;
        int language=e->tracks[k].settings.language;
        e->tracks[k].settings=e->tracks[0].settings;
        e->tracks[k].settings.language=language;
    }
    e->settings_modulated=0;
}

void jv_control(jv_engine *e, int index, double value)
{
    if(index<0 || index>=JV_CONTROL_COUNT || index==JV_CTRL_RETIRED_DICTIONARY || index==JV_CTRL_TIGHT || !isfinite(value))return;
    jv_bind(e);
    value=value<0 ? 0 : value>1 ? 1 : value;
    double previous=e->controls[index];e->controls[index]=value;
    if(index==JV_CTRL_MASTER_VOLUME && previous!=value)
        e->master_gain=.7f*(float)pow(10.0,(value*72-60)/20);
    if(index==JV_CTRL_SPEECH_RATE && previous!=value)
        e->speak.rate=jv_speech_duration_percent(value)/100.;
    if(index==JV_CTRL_VTRX && jv_vtrx_index(previous)!=jv_vtrx_index(value)){
        int pinned=0,affected=0;
        const uint8_t speech_renderer=(uint8_t)(1+jv_vtrx_index(value));
        for(int k=1;k<NTRK;++k){
            if(e->unison_model[k].base_model){
                pinned|=trk[k].voice.active;
                continue;
            }
            if(e->speak_voice[k]){
                /* Release tails retain their renderer. The running phrase
                 * keeps its current phoneme, clock and envelope. */
                if(k>JV_MAX_VOICES || !e->speak.count || !trk[k].voice.active ||
                   trk[k].voice.age!=e->speak.age)continue;
                e->speak_voice[k]=speech_renderer;
            }
            if(sy_sounding_route(&sing[k]).model) {
                pinned|=trk[k].voice.active;
                continue;
            }
            affected|=trk[k].voice.active;
        }
        if(!pinned || affected)e->declick_pending=1;
    }
    if(index==JV_CTRL_MONO && previous>=.5 && value<.5)memset(e->pitch_keys,0,sizeof e->pitch_keys);
    if(index==JV_CTRL_EXT_INPUT && (previous>=.5)!=(value>=.5)){
        if(value>=.5)jv_ext_enter(e);else memset(e->external_keys,0,sizeof e->external_keys);
    }
    if(index==JV_CTRL_VOICES || index==JV_CTRL_MONO)jv_enforce_voice_policy(e,index);
    if(index>JV_CTRL_ARTIC)return;
    for (int k = 0; k < NTRK; ++k)
        set_voice_control(&trk[k].settings, index, value);
}
void jv_text(jv_engine *e, const char *s, int lang)
{
    jv_bind(e);
    memset(e->lyric_languages[0],0,sizeof e->lyric_languages[0]);
    memset(e->lyric_speeds[0],0,sizeof e->lyric_speeds[0]);
    trk[0].settings.language = clamp(lang, LG_ES, LG_N - 1);
    lyr_set(0, s);
    memset(&sing[0], 0, sizeof sing[0]);
    memset(&sing_x[0], 0, sizeof sing_x[0]);
    memset(&sing_w[0], 0, sizeof sing_w[0]);
    memset(&sing_io[0], 0, sizeof sing_io[0]);
}
void jv_text_languages(jv_engine *e,const char *s,int lang,const unsigned char *languages,const unsigned short *speeds)
{
    jv_text(e,s,lang);size_t n=strlen(lyr_txt[0]);if(languages)memcpy(e->lyric_languages[0],languages,n);if(speeds)memcpy(e->lyric_speeds[0],speeds,n*sizeof *speeds);
}
void jv_retarget_languages(jv_engine *e,const char *oldText,const char *newText,int lang,const unsigned char *languages,const unsigned short *speeds,const unsigned short *positions)
{
    if(!e || !oldText || !newText || !languages || !speeds || !positions)return;jv_bind(e);
    size_t length=strlen(newText);if(length>=LYR_LEN)return;
    for(int k=0;k<=JV_MAX_VOICES;++k){
        if(k && (!trk[k].voice.active || e->speak_voice[k]))continue;
        if(strcmp(lyr_txt[k],oldText))continue;
        sing_t *s=&sing[k];unsigned start=positions[s->to],end=positions[(unsigned)s->to+s->tl];
        memcpy(lyr_txt[k],newText,length+1);memset(e->lyric_languages[k],0,LYR_LEN);memcpy(e->lyric_languages[k],languages,length);
        memset(e->lyric_speeds[k],0,sizeof e->lyric_speeds[k]);memcpy(e->lyric_speeds[k],speeds,length*sizeof *speeds);
        trk[k].settings.language=(int16_t)lang;s->lang=(uint8_t)lang;s->jv_word_lang=(uint8_t)lang;s->jv_manual_lang=1;
        s->to=(uint16_t)start;s->tl=(uint16_t)(end>=start ? end-start:0);
        s->jv_word_speed=start<length ? speeds[start]:0;
        s->route=jv_route_before(newText,start);
        size_t count=s->tl;if(count>sy_manual_word_bytes(lang))count=sy_manual_word_bytes(lang);
        memcpy(s->w,newText+start,count);s->w[count]=0;
        if(count){char normalized[24];uint32_t ns=0;sw_t *sw=&sing_w[k];
            uint32_t n=sy_manual_word_for(lex_route_voice(s->route),(uint32_t)lang,normalized,sy_norm_lang((uint32_t)lang,s->w,sizeof s->w,normalized,sizeof normalized),sw->wph,&ns,sw->native);
            s->lexeme=lex_lookup((unsigned)lang,normalized,(unsigned)strlen(normalized));
            sw->wn=(uint8_t)n;sw->wnsy=(uint8_t)ns;sw->wlang=(uint8_t)lang;sw->wok=(uint8_t)(ns!=0);
            if(ns){s->wns=(uint8_t)ns;if(s->wsy>ns)s->wsy=(uint8_t)ns;}}
    }
}
int jv_current_language(jv_engine *e){if(!e)return 0;jv_bind(e);return sing[0].jv_word_lang ? sing[0].jv_word_lang:trk[0].settings.language;}

/* Choir delays articulation events, never audio or the oscillator. Each voice
 * keeps one random offset for the note so events stay ordered and the offset
 * cannot accumulate; all work and storage are allocated outside rendering. */
static int jv_choir_changed(const sing_t *a,const sing_t *b)
{
    return a->nsy!=b->nsy || a->i!=b->i || a->st!=b->st || a->np!=b->np ||
        a->nu!=b->nu || a->cd!=b->cd || a->cdon!=b->cdon || a->to!=b->to ||
        a->tl!=b->tl || a->jv_word_lang!=b->jv_word_lang ||
        a->route.model!=b->route.model || a->route.source!=b->route.source ||
        (a->fast && (a->coda_route.model!=b->coda_route.model || a->coda_route.source!=b->coda_route.source)) ||
        (!!a->tb)!=(!!b->tb) || memcmp(a->ph,b->ph,sizeof a->ph)!=0;
}
static void jv_choir_enqueue(jv_engine *e,struct jv_choir_voice *c,const sing_t *s)
{
    double seconds = jv_dynamic_control(e, JV_CTRL_CHOIR) * (JV_CHOIR_MAX_DELAY_MS / 1000.0);
    uint32_t delay = (uint32_t)(c->offset * seconds * FS / CTL);
    uint32_t due=e->choir_clock+delay;
    if(c->count){unsigned last=(c->head+c->count-1u)%JV_CHOIR_EVENTS;
        if((int32_t)(due-c->events[last].due)<0)due=c->events[last].due;}
    if(c->count==JV_CHOIR_EVENTS){unsigned last=(c->head+c->count-1u)%JV_CHOIR_EVENTS;
        c->events[last].state=*s;c->events[last].due=due;return;}
    unsigned at=(c->head+c->count)%JV_CHOIR_EVENTS;c->events[at].state=*s;c->events[at].due=due;++c->count;
}
static void jv_choir_init(jv_engine *e,int k,const sing_t *initial,const formant_transition *smooth)
{
    struct jv_choir_voice *c=&e->choir[k];c->head=c->count=0;c->age=trk[k].voice.age;
    c->rng=e->noise_seed^(c->age*0x9e3779b9u)^((uint32_t)k*0x85ebca6bu);
    c->offset=(jv_mod_random(&c->rng)+1.f)*.5f;c->audible=*initial;c->smooth=*smooth;
    c->previous=sing[k];c->initialized=1;
    if(jv_choir_changed(initial,&sing[k]))jv_choir_enqueue(e,c,&sing[k]);
}
static void jv_choir_apply(sing_t *out,const sing_t *event)
{
    sing_t old=*out;*out=*event;
    memcpy(out->f,old.f,sizeof out->f);out->ff=old.ff;out->fb=old.fb;out->bm=old.bm;
    out->gv=old.gv;out->ga=old.ga;out->gf=old.gf;out->pv=old.pv;out->pa=old.pa;out->pf=old.pf;
    out->live=old.live;
}
static int jv_choir_prepare(jv_engine *e,int k,int leader,sing_t *logical,formant_transition *logical_smooth)
{
    if(k>JV_MAX_VOICES)return 0;
    struct jv_choir_voice *c=&e->choir[k];
    if(jv_dynamic_control(e,JV_CTRL_CHOIR)<=0 || k==leader){
        if(c->initialized && c->age==trk[k].voice.age){
            jv_choir_apply(&c->audible,&sing[k]);sing[k]=c->audible;sing_x[k]=c->smooth;
        }
        c->initialized=0;return 0;
    }
    if(!c->initialized || c->age!=trk[k].voice.age)jv_choir_init(e,k,&sing[k],&sing_x[k]);
    if(jv_choir_changed(&c->previous,&sing[k]))jv_choir_enqueue(e,c,&sing[k]);
    c->previous=sing[k];
    while(c->count && (int32_t)(e->choir_clock-c->events[c->head].due)>=0){
        jv_choir_apply(&c->audible,&c->events[c->head].state);c->head=(c->head+1u)%JV_CHOIR_EVENTS;--c->count;
    }
    *logical=sing[k];*logical_smooth=sing_x[k];sing[k]=c->audible;sing_x[k]=c->smooth;
    /* Follow the target directly: sweeping the frication resonance across
     * several kHz made delayed choir consonants chirp. Rapid changes are
     * handled by the per-voice frication transition below. */
    uint16_t tb=sing[k].tb;sing[k].tb=0;
    sy_tick(&trk[k],&sing[k],sing[k].jv_word_lang ? sing[k].jv_word_lang:(uint32_t)trk[k].settings.language);
    sing[k].tb=tb;
    return 1;
}
static void jv_choir_finish(jv_engine *e,int k,const sing_t *logical,const formant_transition *logical_smooth)
{
    e->choir[k].audible=sing[k];e->choir[k].smooth=sing_x[k];sing[k]=*logical;sing_x[k]=*logical_smooth;
}
int jv_held_notes(jv_engine *e){if(!e)return 0;int count=0;for(int k=1;k<=JV_MAX_VOICES;++k)count+=e->key_down[k] && e->tracks[k].voice.active;return count;}
int jv_line_finished(jv_engine *e){
    if(!e)return 0;jv_bind(e);const sing_t *s=&sing[0];uint32_t a=0,b=0,mel=0;
    jv_lyric_route route=s->route;
    return s->live && s->wns && s->wsy>=s->wns && !sy_routed_token(lyr_txt[0],(uint32_t)s->to+s->tl,&a,&b,&mel,&route);
}
static int jv_follow_leader(jv_engine *e){
    int leader=0;
    for(int k=1;k<=JV_MAX_VOICES;++k){
        if(!trk[k].voice.active || !e->key_down[k] || !sing[k].np)continue;
        if(!leader || trk[k].voice.age<trk[leader].voice.age)leader=k;
    }
    return leader;
}
static int jv_chords_leader(jv_engine *e){
    int leader=0;if(e->controls[JV_CTRL_CHORDS]<.25)return 0;
    for(int k=1;k<=JV_MAX_VOICES;++k){
        if(!jv_note_is_held(e,k) || !sing[k].np)continue;
        if(!leader || trk[k].voice.age<trk[leader].voice.age)leader=k;
    }
    return leader;
}
int jv_chords_joining(jv_engine *e){if(!e)return 0;jv_bind(e);return jv_chords_leader(e)!=0;}
int jv_follow_at_end(jv_engine *e){
    if(!e)return 0;jv_bind(e);int k=jv_follow_leader(e);if(!k)return 0;
    const sing_t *s=&sing[k];uint32_t a=0,b=0,mel=0;
    jv_lyric_route route=s->route;
    return (unsigned)s->i+1u>=s->np && s->wsy>=s->wns && !sy_routed_token(lyr_txt[k],(uint32_t)s->to+s->tl,&a,&b,&mel,&route);
}
void jv_follow_new_line(jv_engine *e){
    if(!e)return;jv_bind(e);int leader=0;
    for(int k=1;k<=JV_MAX_VOICES;++k){
        voice_slot *t=&trk[k];sing_t *s=&sing[k];
        if(!t->voice.active || !e->key_down[k])continue;
        lyr_set(k,lyr_txt[0]);
        memcpy(e->lyric_languages[k],e->lyric_languages[0],LYR_LEN);
        memcpy(e->lyric_speeds[k],e->lyric_speeds[0],sizeof e->lyric_speeds[k]);
        t->settings.language=trk[0].settings.language;s->lang=(uint8_t)t->settings.language;s->gen=lyr_gen[k];
        s->route=(jv_lyric_route){0};
        s->jv_manual_lang=0;s->jv_word_lang=0;s->to=s->tl=0;s->wsy=s->wns=0;s->i=s->np;
        set_consonant_timing(t,&sing_io[k],0);advance_note_syllable(t,s,(uint32_t)t->settings.language);leader=k;
    }
    if(leader){sing[0]=sing[leader];sing_w[0]=sing_w[leader];}
}
void jv_follow(jv_engine *e)
{
    if(!e)return;jv_bind(e);int leader=jv_follow_leader(e);if(!leader)return;
    {
        voice_slot *t=&trk[leader];sing_t *s=&sing[leader];
        uint32_t lang=(uint32_t)clamp(s->jv_word_lang ? s->jv_word_lang:t->settings.language,LG_ES,LG_N-1);
        set_consonant_timing(t,&sing_io[leader],s->jv_word_speed);
        if((unsigned)s->i+1u<s->np){
            ++s->i;s->st=0;s->cdon=(uint8_t)(s->i>=s->cd);phoneme_clock_enter(s,lang);
        }else{
            s->i=s->np;s->st=0;advance_note_syllable(t,s,lang);
        }
    }
    const sing_t *source=&sing[leader];
    for(int k=1;k<=JV_MAX_VOICES;++k){
        if(k==leader || !trk[k].voice.active || !e->key_down[k])continue;
        sing_t *s=&sing[k];
        s->route=source->route;s->coda_route=source->coda_route;
        s->to=source->to;s->tl=source->tl;s->wsy=source->wsy;s->wns=source->wns;s->mel=source->mel;
        s->prem=source->prem;s->tpl=source->tpl;s->tps=source->tps;s->fem=source->fem;s->phr=source->phr;s->nsy=source->nsy;
        memcpy(s->ph,source->ph,sizeof s->ph);s->np=source->np;s->nu=source->nu;s->cd=source->cd;
        memcpy(s->native,source->native,sizeof s->native);
        s->native_age=source->native_age;s->native_blocks=source->native_blocks;
        s->lexeme=source->lexeme;s->ich_mask=source->ich_mask;
        s->jv_consonant_unit=source->jv_consonant_unit;s->ntel_spelling=source->ntel_spelling;
        s->lex_syllable_index=source->lex_syllable_index;s->lex_syllable_count=source->lex_syllable_count;
        s->i=source->i;s->st=source->st;s->cdon=source->cdon;s->fast=source->fast;s->tb=source->tb;
        memcpy(s->w,source->w,sizeof s->w);s->jv_word_lang=source->jv_word_lang;s->jv_manual_lang=source->jv_manual_lang;s->jv_word_speed=source->jv_word_speed;
        memcpy(lyr_txt[k],lyr_txt[leader],LYR_LEN);memcpy(e->lyric_languages[k],e->lyric_languages[leader],LYR_LEN);
        memcpy(e->lyric_speeds[k],e->lyric_speeds[leader],sizeof e->lyric_speeds[k]);
        trk[k].settings.language=trk[leader].settings.language;s->lang=source->lang;sing_w[k]=sing_w[leader];
    }
    sing[0]=sing[leader];sing_w[0]=sing_w[leader];
}
/* Snapshot the preceding chord before allocating the next one. Simultaneous
 * note-ons choose distinct nearest prior pitches where possible. */
static double jv_glide_start(jv_engine *e,int channel,int note,int chord)
{
    if(channel<0 || channel>=16)return note;
    if(!chord || !e->glide_epoch)++e->glide_epoch;
    if(e->glide_group[channel]!=e->glide_epoch){
        e->glide_group[channel]=e->glide_epoch;
        e->glide_source_count[channel]=e->glide_source_used[channel]=0;
        uint32_t ages[JV_MAX_VOICES];int count=0;
        for(int k=1;k<=JV_MAX_VOICES && count<JV_MAX_VOICES;++k){voice_t *v=&trk[k].voice;
            if(!v->active || trk[k].midi_channel!=channel)continue;
            int duplicate=0;for(int j=0;j<count;++j)if(ages[j]==v->age)duplicate=1;
            if(!duplicate){ages[count]=v->age;e->glide_sources[channel][count++]=e->glide_now[k];}
        }
        if(!count && e->glide_last_valid[channel])e->glide_sources[channel][count++]=e->glide_last[channel];
        e->glide_source_count[channel]=(uint8_t)count;
    }
    int count=e->glide_source_count[channel],best=-1;double distance=1e9;
    for(int pass=0;pass<2 && best<0;++pass)for(int i=0;i<count;++i){
        if(!pass && (e->glide_source_used[channel]&(UINT64_C(1)<<i)))continue;
        double d=fabs(e->glide_sources[channel][i]-note);
        if(d<distance){distance=d;best=i;}
    }
    double start=best<0 ? note:e->glide_sources[channel][best];
    if(best>=0)e->glide_source_used[channel]|=(UINT64_C(1)<<best);
    e->glide_last[channel]=note;e->glide_last_valid[channel]=1;
    return start;
}
enum { JV_UNISON_MODEL_GROUP = 4 };
static int jv_unison_layer_model(int base, int layer)
{
    static const int models[]={JV_VTRX_OFF,JV_VTRX_VT06,JV_VTRX_SV01,JV_VTRX_SV02};
    if(layer<JV_UNISON_MODEL_GROUP)return base;
    int start=base>=JV_VTRX_VT06HF ? base-1:base;
    return models[(start+layer/JV_UNISON_MODEL_GROUP)%4];
}

/* Layer order is also the Detune/Image spread and the LFO Decouple phase. */
static void jv_spread_layers(jv_engine *e,int k,int layer,int layers,int sub)
{
    int main_count=layers-sub;
    int is_sub=layer>=main_count;
    int count=is_sub ? sub:main_count;
    int pos=is_sub ? layer-main_count:layer;
    e->octave_offset[k]=is_sub ? -12:0;
    e->detune_position[k]=e->pan_position[k]=count<2 ? 0 : 2.f*pos/(count-1)-1;
    e->mod_offset[k]=(double)layer/layers;
    e->unison_layers[k]=(uint8_t)layers;
}

/* Shared unison distributes the fixed layer budget only at a new note-on. Once
 * removed, layers are never re-created when other notes are released. */
static void jv_release_slot(jv_engine *e,int k);
static void jv_unison_remove_layer(jv_engine *e,int k,int preserve)
{
    if(preserve){e->key_down[k]=0;jv_release_slot(e,k);jv_preserve_release(e,k);}
    else {jv_fade_replaced(e,k);trk[k].voice.active=trk[k].voice.gate=0;e->key_down[k]=0;}
}
static int jv_shared_unison_budget(jv_engine *e,int cap,int preserve)
{
    uint32_t ages[JV_MAX_VOICES];int counts[JV_MAX_VOICES];int groups=0;
    const int limit=preserve ? JV_MAX_VOICES:cap;
    for(int k=1;k<=limit;++k){voice_t *v=&trk[k].voice;if(!jv_note_is_held(e,k))continue;
        int g=0;while(g<groups && ages[g]!=v->age)++g;
        if(g==groups){ages[groups]=v->age;counts[groups]=0;++groups;}++counts[g];
    }
    while(groups>=cap){
        int oldest=0;for(int g=1;g<groups;++g)if(ages[g]<ages[oldest])oldest=g;
        for(int k=1;k<=limit;++k)if(jv_note_is_held(e,k) && trk[k].voice.age==ages[oldest])jv_unison_remove_layer(e,k,preserve);
        for(int g=oldest;g+1<groups;++g){ages[g]=ages[g+1];counts[g]=counts[g+1];}--groups;
    }
    int budget=cap/(groups+1);
    for(int g=0;g<groups;++g)while(counts[g]>budget){
        int remove=0, last_mixed_layer=0,main_count=0,sub_count=0;float closest=2;
        for(int k=1;k<=limit;++k)if(jv_note_is_held(e,k) && trk[k].voice.age==ages[g]){
            if(e->octave_offset[k]<0)++sub_count;else ++main_count;
        }
        for(int k=1;k<=limit;++k)if(jv_note_is_held(e,k) && trk[k].voice.age==ages[g]){
            if(e->unison_model[k].base_model){
                if(!remove || e->unison_model[k].layer>last_mixed_layer){
                    last_mixed_layer=e->unison_model[k].layer;remove=k;
                }
                continue;
            }
            if(e->octave_offset[k]>=0 && main_count==1 && sub_count>0)continue;
            float distance=fabsf(e->pan_position[k]);if(distance<closest){closest=distance;remove=k;}}
        if(!remove)break;
        jv_unison_remove_layer(e,remove,preserve);--counts[g];
    }
    for(int k=1;k<=limit;++k)if(e->unison_model[k].base_model && jv_note_is_held(e,k))
        for(int g=0;g<groups;++g)if(trk[k].voice.age==ages[g]){
            int n=counts[g];
            int sub=e->controls[JV_CTRL_SUB]>=.5 && n>1 ? clamp(n/2,1,8):0;
            jv_spread_layers(e,k,e->unison_model[k].layer,n,sub);
            break;
        }
    return budget;
}
/* Legato transfer changes the controlling note without restarting the
 * oscillator, filter, envelopes, or the currently sounding phoneme. */
static void jv_ext_transfer(jv_engine *e,int slot,const struct jv_mono_key *key)
{
    voice_slot *t=&trk[slot];voice_t *v=&t->voice;
    double from=e->glide_now[slot],seconds=e->controls[JV_CTRL_GLIDE]*e->controls[JV_CTRL_GLIDE]*10.0;
    int direction=(int)(e->controls[JV_CTRL_GLIDE_DIRECTION]*2+.5);
    if((direction==1 && key->note<=from) || (direction==2 && key->note>=from))seconds=0;
    e->glide_from[slot]=from;e->glide_elapsed[slot]=0;
    e->glide_duration[slot]=e->glide_base_duration[slot]=(uint32_t)(seconds*FS+.5);
    if(!e->glide_duration[slot])e->glide_now[slot]=key->note;
    v->note=key->note;v->age=key->age;v->vel=e->controls[JV_CTRL_VELO]>=.5 ? key->velocity:100;
    t->midi_channel=key->channel;e->ids[slot]=key->id;e->key_down[slot]=1;e->choir_release_blocks[slot]=0;
}
/* Continue the selected note (or every pitch owned by one CH1 rhythm key).
 * A negative source pitch selects the newest physically held note in MONO. */
int jv_legato_note(jv_engine *e, int channel, int *source_pitch, int *source_id,
                   int split, int pitch, int id, int velocity, int chord)
{
    jv_bind(e);
    int leader=0;
    for(int k=1;k<=JV_MAX_VOICES;++k){
        const voice_t *v=&trk[k].voice;
        if(!e->key_down[k] || !v->active || !v->gate || e->speak_voice[k] ||
           (trk[k].midi_channel&15)!=channel)continue;
        if(split){
            if(e->ids[k]!=*source_id)continue;
        }else if(*source_pitch>=0 && (v->note!=*source_pitch ||
                    (*source_id>=0 && e->ids[k]!=*source_id)))continue;
        if(!leader || (*source_pitch<0 ? v->age>trk[leader].voice.age :
                                         v->age<trk[leader].voice.age))leader=k;
    }
    if(!leader || !sing[0].np || lyr_gen[leader]!=lyr_gen[0])return 0;
    const uint32_t old_age=trk[leader].voice.age;
    *source_pitch=trk[leader].voice.note;
    *source_id=e->ids[leader];
    if(!chord){
        /* Read the next syllable from the global lyric position. The note transition
         * uses this voice's unfinished coda and its existing formant state. */
        sing_t *s=&sing[leader];
        memcpy(s,&sing[0],offsetof(sing_t,ph));
        memcpy(s->w,sing[0].w,sizeof s->w);
        sing_w[leader]=sing_w[0];
        sing_note(&trk[leader]);
        sing_block(&trk[leader]);
        sing[0]=*s;
        sing_w[0]=sing_w[leader];
        sing_io[0]=sing_io[leader];
        sing_x[0]=sing_x[leader];
    }
    struct jv_mono_key key={++e->age,id,(uint8_t)channel,(uint8_t)pitch,(uint8_t)velocity};
    for(int k=1;k<=JV_MAX_VOICES;++k){
        voice_t *v=&trk[k].voice;
        if(!e->key_down[k] || !v->active || (split ? e->ids[k]!=*source_id : v->age!=old_age))continue;
        /* Keep each layer's resonators, oscillator, noise and envelope. */
        memcpy(&sing[k],&sing[0],offsetof(sing_t,f));
        memcpy(sing[k].w,sing[0].w,sizeof sing[k].w);
        sing_w[k]=sing_w[0];
        if(split)v->vel=e->controls[JV_CTRL_VELO]>=.5 ? velocity:100;
        else {
            jv_ext_transfer(e,k,&key);
            if(e->choir[k].initialized)e->choir[k].age=key.age;
        }
    }
    if(!split){e->glide_last[channel]=pitch;e->glide_last_valid[channel]=1;}
    return 1;
}
void jv_note_on(jv_engine *e, int channel, int note, int vel, int chord, int note_id)
{
    jv_bind(e);
    if(e->route_count && channel>=0 && channel<16){
        float sources[JV_MS_COUNT];memcpy(sources,e->matrix_global_sources,sizeof sources);
        sources[JV_MS_WHEEL]=(float)e->mod_target[channel];sources[JV_MS_EXPRESSION]=(float)e->expression[channel];
        sources[JV_MS_BEND]=(float)e->bend_target[channel];sources[JV_MS_AFTERTOUCH]=(float)e->aftertouch[channel];
        e->matrix_global_offsets[0]=e->matrix_global_offsets[1]=0;
        for(int i=0;i<e->route_count;++i){const jv_mod_slot *route=&e->modulation.slots[e->routes[i]];
            if(route->destination==10)e->matrix_global_offsets[0]+=route->amount*sources[route->source];
            else if(route->destination==37)e->matrix_global_offsets[1]+=route->amount*sources[route->source];}
    }
    if(!e->speak_starting && channel==1 && e->controls[JV_CTRL_MONO]>=.5){
        if(note<0 || note>127)return;
        int slot=0;for(int i=0;i<128;++i){if(!e->pitch_keys[i].age){slot=i;break;}if(e->pitch_keys[i].age<e->pitch_keys[slot].age)slot=i;}
        struct jv_mono_key *key=&e->pitch_keys[slot];key->age=++e->pitch_key_age;key->note=(uint8_t)note;key->id=note_id;key->channel=1;
        return;
    }
    /* A release tail owns its remaining phonemes. Only a held note can
     * supply the initial articulation when new Choir layers join it. */
    int oldest_held=0;
    for(int k=1;k<=JV_MAX_VOICES;++k)
        if(jv_note_is_held(e,k) && (!oldest_held || trk[k].voice.age<trk[oldest_held].voice.age))oldest_held=k;
    const int choir_prior=jv_dynamic_control(e,JV_CTRL_CHOIR)>0 ? oldest_held:0;
    sing_t choir_previous;formant_transition choir_previous_smooth;
    if(choir_prior){struct jv_choir_voice *c=&e->choir[choir_prior];
        choir_previous=c->initialized ? c->audible:sing[choir_prior];
        choir_previous_smooth=c->initialized ? c->smooth:sing_x[choir_prior];}
    const int external=e->controls[JV_CTRL_EXT_INPUT]>=.5;
    if(external && e->controls[JV_CTRL_VELO]>=.5 && vel<=0)return;
    /* CHORDS joins the oldest held note, including pedal-held notes. */
    int chord_leader=jv_chords_leader(e);
    sing_t held_sing;formant_transition held_x;sing_io_t held_io;sw_t held_word;
    char held_text[LYR_LEN];uint8_t held_languages[LYR_LEN];uint16_t held_speeds[LYR_LEN];int16_t held_language=0;
    if(chord_leader){
        held_sing=sing[chord_leader];held_x=sing_x[chord_leader];held_io=sing_io[chord_leader];held_word=sing_w[chord_leader];
        memcpy(held_text,lyr_txt[chord_leader],LYR_LEN);memcpy(held_languages,e->lyric_languages[chord_leader],LYR_LEN);
        memcpy(held_speeds,e->lyric_speeds[chord_leader],sizeof held_speeds);held_language=trk[chord_leader].settings.language;
        sing[0]=held_sing;sing_w[0]=held_word;
        if(e->controls[JV_CTRL_CHORDS]<.75){
            /* Restart the current syllable, skipping any carried previous coda. */
            held_sing.i=held_sing.fast<held_sing.np ? held_sing.fast:0;
            held_sing.st=0;held_sing.cdon=0;
            set_consonant_timing(&trk[chord_leader],&held_io,held_sing.jv_word_speed);
            uint32_t lang=(uint32_t)clamp(held_sing.jv_word_lang ? held_sing.jv_word_lang:held_language,LG_ES,LG_N-1);
            phoneme_clock_enter(&held_sing,lang);
        }
    }
    int direction=(int)(e->controls[JV_CTRL_GLIDE_DIRECTION]*2+.5);
    int last_valid=channel>=0 && channel<16 && e->glide_last_valid[channel];
    double last_pitch=last_valid ? e->glide_last[channel]:note;
    double start_pitch=jv_glide_start(e,channel,note,chord);
    /* Directional glide follows the last played MIDI note, even if a nearer
     * polyphonic voice is still sounding or its release tail is active. */
    if(direction)start_pitch=last_pitch;
    const uint32_t age=++e->age;
    if(external){
        jv_ext_key_add(e,channel,note,vel,note_id,age);
        if(chord_leader && e->controls[JV_CTRL_CHORDS]>=.75){
            int latest=jv_ext_latest_key(e);if(latest>=0)jv_ext_transfer(e,chord_leader,&e->external_keys[latest]);
            return;
        }
    }
    const int preserve=!external && e->controls[JV_CTRL_UNISON]>=.5 && e->controls[JV_CTRL_UNISON3]>=.5;
    if(!e->split_layers && !external && e->controls[JV_CTRL_MONO]>=.5){
        /* Keep the outgoing waveform for a short independent fade. */
        for(int k=1;k<=JV_MAX_VOICES;++k){
            if(preserve){if(jv_note_is_held(e,k)){int ch=trk[k].midi_channel&15;e->key_down[k]=0;if(!e->sustain[ch])jv_release_slot(e,k);}}
            else {jv_fade_replaced(e,k);memset(&trk[k].voice,0,sizeof trk[k].voice);}}
    }

    if (!e->speak_starting && !chord_leader && (!chord || !sing[0].live)) {
        trk[0].voice.active = trk[0].voice.gate = 1;
        trk[0].voice.env_out = 32700;
        if (!oldest_held && sing[0].np) {
            /* Keep the lyric position, but start the new mouth shape and
             * noise gains from rest. The preceding voice renders its tail. */
            sing[0].live = 0;
            sing[0].ga = sing[0].gf = 0;
        }
        sing_note(&trk[0]);
        sing_block(&trk[0]);
    }
    const int unison=!external && e->controls[JV_CTRL_UNISON]>=.5;
    const int raw_requested=e->split_layers ? e->split_layers : 1+(int)(jv_dynamic_control(e,JV_CTRL_VOICES)*63+.5);
    const int requested=raw_requested;
    const int sub_on=unison && e->controls[JV_CTRL_SUB]>=.5;
    const int cap=e->split_layers ? JV_MAX_VOICES : external ? 1:(unison ? requested+(sub_on && requested<4 ? 1:0):requested);
    /* Set compensation once per new stack. Existing notes keep their level
     * across mode/count changes and throughout their release tails. */
    /* Independent layers add in power. Limit attenuation to -12 dB. */
    const float stack_gain=unison ? fmaxf(.25118864f,1.f/sqrtf((float)(e->split_layers ? requested:cap))):1.0f;
    const int mixed=unison && e->controls[JV_CTRL_UNISON_MODELS]>=.5;
    const uint8_t base_model=mixed ? (uint8_t)(1+jv_vtrx_index(e->controls[JV_CTRL_VTRX])) : 0;
    const int shared=!e->split_layers && unison && (e->controls[JV_CTRL_UNISON2]>=.5 || preserve || mixed) && e->controls[JV_CTRL_MONO]<.5;
    if(preserve)for(int k=1;k<=JV_MAX_VOICES;++k)jv_preserve_release(e,k);
    const int immediate_attack=preserve && e->controls[JV_CTRL_CHORDS]>=.25 && e->controls[JV_CTRL_CHORDS]<.75;
    const int nv=unison ? (e->split_layers ? requested : shared ? jv_shared_unison_budget(e,cap,preserve):cap):1;
    const int sub_count=sub_on ? (nv==cap ? (requested<4 ? 1:(requested/2<8 ? requested/2:8)):
        nv<4 ? (nv>1 ? 1:0):(nv/2<8 ? nv/2:8)):0;
    const int main_count=nv-sub_count;
    static const float VP[8]={-1,1,-.5f,.5f,-.75f,.75f,-.25f,.25f};
    static const float FP[9]={0,1,-1,.5f,-.5f,.75f,-.75f,.25f,-.25f};
    for(int sub=0;sub<nv;++sub) {
        const int is_sub=sub>=main_count;
        const int group_count=is_sub ? sub_count:main_count, group_index=is_sub ? sub-main_count:sub;
        int slot=external ? jv_ext_voice():0;if(!slot)slot=1;
        for(int k=1;!external && k<=(preserve ? JV_MAX_VOICES:cap);++k) {
            if(!trk[k].voice.active){slot=k;break;}
            const int held=jv_note_is_held(e,k), slot_held=jv_note_is_held(e,slot);
            if(preserve && !held && (slot_held || e->envelope[k]<e->envelope[slot]))slot=k;
            else if(shared && !held && slot_held)slot=k;
            else if((!preserve || (held && slot_held)) && (!shared || held==slot_held) && trk[k].voice.age<trk[slot].voice.age)slot=k;
        }
        voice_slot *t = &trk[slot];
        /* Replacing a sounding unison layer (or a stolen poly voice) removes
         * its current waveform. Apply the same short stereo correction as Mono. */
        if(t->voice.active)jv_fade_replaced(e,slot);
        t->settings = trk[0].settings;
        memcpy(lyr_txt[slot],chord_leader ? held_text:lyr_txt[0],LYR_LEN);
        memcpy(e->lyric_languages[slot],chord_leader ? held_languages:e->lyric_languages[0],LYR_LEN);
        memcpy(e->lyric_speeds[slot],chord_leader ? held_speeds:e->lyric_speeds[0],sizeof e->lyric_speeds[slot]);
        lyr_gen[slot] = lyr_gen[0];
        sing[slot] = chord_leader ? held_sing:sing[0];sing_x[slot] = chord_leader ? held_x:sing_x[0];sing_io[slot] = chord_leader ? held_io:sing_io[0];
        sing_w[slot] = chord_leader ? held_word:sing_w[0];
        if(chord_leader){t->settings.language=held_language;sing[slot].gen=lyr_gen[slot];}
        voice_t *v = &t->voice;memset(v, 0, sizeof *v);
        if (slot>e->last_slot) e->last_slot=slot;
        v->note = (uint8_t)note;v->vel = (uint8_t)(e->controls[JV_CTRL_VELO]>=.5 ? vel:100);v->active = v->gate = 1;
        v->age = age;
        e->votrax[slot][0].profile=e->votrax[slot][1].profile=0;
        e->sv02[slot][0].initialized=e->sv02[slot][1].initialized=0;
        e->rendered[slot]=(struct jv_render_route){0};
        e->voice_end[slot]=(struct jv_voice_end){0};
        e->speak_voice[slot]=e->speak_pause[slot]=0;
        e->choir[slot].initialized=0;
        /* Let the first layer of a red CHORDS retrigger articulate immediately. */
        if(choir_prior && !external && (!immediate_attack || sub!=0))
            jv_choir_init(e,slot,&choir_previous,&choir_previous_smooth);
        if(unison && sub)v->history.phase=noise32(&e->noise); /* decorrelate layered oscillators */
        e->ids[slot] = note_id;t->midi_channel = (int16_t)channel;
        e->split_muted[slot]=0;e->split_gain[slot]=1;
        jv_mod_note_on(&e->mod_voice[slot],e->noise_seed^(age*0x9e3779b9u));
        /* Independent draw for each layer, separate from the shared note draw
         * and from the RNG used by sample-and-hold LFOs. */
        uint32_t voice_random=e->noise_seed^(age*0x9e3779b9u)^((uint32_t)(sub+1)*0x85ebca6bu);
        voice_random^=voice_random>>16;voice_random*=0x7feb352du;
        voice_random^=voice_random>>15;voice_random*=0x846ca68bu;voice_random^=voice_random>>16;
        e->mod_voice[slot].random_voice=jv_mod_random(&voice_random);
        e->mod_pitch[slot]=0;e->voice_mod_phase[slot]=e->mod_phase;
        for(int lfo=0;lfo<JV_MOD_LFOS;++lfo)e->mod_voice[slot].phase[lfo]=e->modulation.lfo[lfo].restart ? 0:(float)e->lfo_shared_phase[lfo];
        memset(e->matrix_parameter_offsets[slot],0,sizeof e->matrix_parameter_offsets[slot]);e->lfo3_track_smooth[slot]=0;e->ring_depth_current[slot]=0;
        e->ring_rng[slot]=e->noise_seed^(age*0x85ebca6bu)^0xc2b2ae35u;
        e->ring_held[slot]=jv_mod_random(&e->ring_rng[slot]);
        e->mod_level_current[slot]=1;
        for(int route=0;route<e->route_count;++route){
            const jv_mod_slot *m=&e->modulation.slots[e->routes[route]];
            if(m->destination==JV_CONTROL_COUNT+5 && m->amount>0 &&
               ((m->source>=JV_MS_ENV1 && m->source<=JV_MS_ENV2) || m->source==JV_MS_WHEEL))
                e->mod_level_current[slot]=0;
        }
        e->poly_pressure[slot]=0;
        uint32_t timbre_seed=e->noise_seed ^ (age*0x9e3779b9u) ^ ((uint32_t)slot*0x85ebca6bu) ^ 0x4f6c29d1u;
        for(int j=0;j<4;++j)e->choir_timbre[slot][j]=(sub==0 && !oldest_held) ? 0:jv_mod_random(&timbre_seed);
        e->choir_timbre_amount[slot]=0;
        memset(&e->divide[slot],0,sizeof e->divide[slot]);
        e->carrier_shape[slot]=0;e->pwm_smooth[slot]=0;e->hiss_smooth[slot]=(float)e->controls[JV_CTRL_HISS];
        e->edge_low_state[slot][0]=e->edge_low_state[slot][1]=0;
        e->edge_presence_state[slot][0]=e->edge_presence_state[slot][1]=0;
        e->edge_low_mix[slot]=e->edge_clip_mix[slot]=0;
        e->fric_freq[slot]=e->fric_bandwidth[slot]=0;e->fric_noise_level[slot]=1;
        for(int j=0;j<3;++j)e->formant_wet[slot][j]=32768;
        e->zerfall_smooth[slot]=(float)e->controls[JV_CTRL_ZERFALL];
        e->unison_voice_gain[slot]=stack_gain;
        e->unison_layers[slot]=(uint8_t)nv;
        e->unison_model[slot]=(struct jv_unison_voice){base_model,(uint8_t)sub};
        e->key_down[slot]=1;e->choir_release_blocks[slot]=0;
        e->octave_offset[slot]=is_sub ? -12:0;
        /* Mirror the same formant on matching stereo positions within each
         * octave, alternating the offsets of successive pairs. */
        int16_t formant=0;
        if(unison && group_count>1){
            if(group_count==2)formant=(int16_t)((sub_on && nv>2 ? (is_sub ? -1:1):(group_index ? -1:1))*192);
            else if(group_count==3)formant=(int16_t)((group_index==1 ? -1:1)*(is_sub ? -1:1)*192);
            else {int pairs=group_count/2;
                if((group_count&1) && group_index==pairs)formant=0;
                else {int pair=group_index<pairs ? group_index:group_count-1-group_index;
                    int rank=(pair&1) ? pairs-1-pair/2:pair/2;
                    formant=(int16_t)lround((1.0-2.0*rank/(pairs-1))*192.0);}}
        }else if(!unison && !external)formant=(int16_t)lround(FP[(slot-1)%9]*192.0);
        e->formant_offset16[slot]=formant;
        e->detune_position[slot]=external ? 0:unison ? (group_count==1 ? 0 : 2.0f*group_index/(group_count-1)-1) : VP[(slot-1)%8];
        e->mod_offset[slot]=external ? 0:unison ? (double)sub/nv:fmod((slot-1)*.6180339887498949,1.0);

        e->pan_position[slot]=external ? 0:unison ? (group_count==1 ? 0 : 2.0f*group_index/(group_count-1)-1) : VP[(slot-1)%8];
        e->pan_current[slot]=e->pan_position[slot]*(float)e->controls[JV_CTRL_IMAGE];
        e->right_history[slot] = v->history;
        e->release_level[slot]=e->drain_blocks[slot]=0;
        e->onset_frames[slot]=0;e->onset_length[slot]=external ? JV_TAIL_FRAMES:JV_ONSET_FRAMES;
        e->envelope[slot]=0;
        e->glide_from[slot]=e->glide_now[slot]=start_pitch;
        e->glide_elapsed[slot]=0;
        double seconds=e->controls[JV_CTRL_GLIDE]*e->controls[JV_CTRL_GLIDE]*10.0;
        if((direction==1 && note<=start_pitch) || (direction==2 && note>=start_pitch))seconds=0;
        if(unison && nv>1 && e->controls[JV_CTRL_SWARM]>0){
            double position=2.0*sub/(nv-1)-1.0;
            seconds=fmin(10.0,seconds*pow(4.0,position*e->controls[JV_CTRL_SWARM]));
        }
        e->glide_duration[slot]=(uint32_t)(seconds*FS+.5);
        e->glide_base_duration[slot]=e->glide_duration[slot];
        if(!e->glide_duration[slot])e->glide_now[slot]=note;
    }
}
static void jv_release_slot(jv_engine *e,int k)
{
    voice_t *v=&trk[k].voice;
    e->choir_release_blocks[k]=0;
    if(!v->active || !v->gate)return;
    v->gate=0;
    jv_mod_config release=e->modulation;
    for(int env=0;env<JV_MOD_ENVS;++env){int id=37+env*4;float offset=e->matrix_parameter_offsets[k][id];
        if(offset!=0){float n=jv_mod_clamp(release.parameters[id]+offset,0,1);release.env[env].release=n*n*10;}}
    jv_mod_note_off(&e->mod_voice[k],&release);
    e->release_level[k]=(uint16_t)e->envelope[k];
}
/* Independent random note-off spread; no delay for the first voice. */
static void jv_choir_release(jv_engine *e,int k,int delayed)
{
    if(delayed && jv_dynamic_control(e,JV_CTRL_CHOIR)>0 && e->controls[JV_CTRL_EXT_INPUT]<.5){
        uint32_t seed=e->noise_seed ^ trk[k].voice.age*0x9e3779b9u ^ (uint32_t)k*0x85ebca6bu ^ e->choir_clock*0xc2b2ae35u ^ 0x27d4eb2fu;
        float random=(jv_mod_random(&seed)+1.f)*.5f;
        unsigned blocks=(unsigned)(random*jv_dynamic_control(e,JV_CTRL_CHOIR)*(.2*FS/CTL));
        if(blocks){e->choir_release_blocks[k]=(uint16_t)blocks;return;}
    }
    jv_release_slot(e,k);
}
void jv_sustain(jv_engine *e,int channel,double value)
{
    if(channel<0 || channel>=16 || !isfinite(value))return;
    jv_bind(e);
    int down=value>=.5;
    if(e->sustain[channel] && !down){
        int first=1;
        for(int k=1;k<=JV_MAX_VOICES;++k)
            if(trk[k].midi_channel==channel && !e->key_down[k] && jv_note_is_held(e,k)){
                jv_choir_release(e,k,!first);first=0;
            }
    }
    if(channel==1 && e->sustain[channel] && !down)for(int i=0;i<128;++i)if(!e->pitch_keys[i].channel)e->pitch_keys[i].age=0;
    e->sustain[channel]=(uint8_t)down;
}
/* Each pitch belongs to one rhythm note. Keep its text and envelope
 * independent of subsequent changes to the chord keyboard. */
void jv_split_note_on(jv_engine *e, int note, int velocity, int chord, int note_id, int layers, int mono)
{
    jv_bind(e);
    if (!chord && mono) {
        for (int k=1;k<=JV_MAX_VOICES;++k) {
            if (e->controls[JV_CTRL_UNISON]>=.5 && e->controls[JV_CTRL_UNISON3]>=.5) {
                if(jv_note_is_held(e,k)){int channel=trk[k].midi_channel&15;e->key_down[k]=0;if(!e->sustain[channel])jv_release_slot(e,k);}
                jv_preserve_release(e,k);
            } else {
                if(trk[k].voice.active)jv_fade_replaced(e,k);
                memset(&trk[k].voice,0,sizeof trk[k].voice);
                e->key_down[k]=0;
            }
        }
    }
    double chords=e->controls[JV_CTRL_CHORDS];
    if(chord)e->controls[JV_CTRL_CHORDS]=0;
    e->split_layers=clamp(layers,1,JV_MAX_VOICES);
    jv_note_on(e,0,note,velocity,chord,note_id);
    e->split_layers=0;
    e->controls[JV_CTRL_CHORDS]=chords;
}
/* Retune an already sounding rhythm group without restarting its articulation.
 * Reuse whole unison stacks first; clone a stack when the chord gets larger.
 * Spare stacks stay silent and keep their articulation for a later CH2 note. */
void jv_split_revoice(jv_engine *e, int note_id, const unsigned char *notes, int count, int layers)
{
    jv_bind(e);
    layers=clamp(layers,1,JV_MAX_VOICES);
    if(count<0)count=0;if(count>JV_MAX_VOICES)count=JV_MAX_VOICES;
    uint32_t ages[JV_MAX_VOICES];int representatives[JV_MAX_VOICES],used[JV_MAX_VOICES]={0},groups=0;
    for(int k=1;k<=JV_MAX_VOICES;++k){
        if(!trk[k].voice.active || !e->key_down[k] || e->ids[k]!=note_id)continue;
        uint32_t age=trk[k].voice.age;int g=0;while(g<groups && ages[g]!=age)++g;
        if(g==groups){ages[groups]=age;representatives[groups++]=k;}
    }
    if(!groups)return;
    int assignments[JV_MAX_VOICES];for(int n=0;n<count;++n)assignments[n]=-1;
    /* Preserve matching pitches before reusing any other stack. */
    for(int n=0;n<count;++n)for(int g=0;g<groups;++g)
        if(!used[g] && trk[representatives[g]].voice.note==notes[n]){
            assignments[n]=g;used[g]=1;break;
        }
    for(int n=0;n<count;++n)if(assignments[n]<0)
        for(int g=0;g<groups;++g)if(!used[g]){
            assignments[n]=g;used[g]=1;break;
        }
    /* Reserve space before growing any pitch. Muted stacks from a larger
     * chord must not occupy the budget of the remaining mixed-model voices. */
    if(count && e->unison_model[representatives[0]].base_model){
        for(int k=1;k<=JV_MAX_VOICES;++k){
            if(!trk[k].voice.active || !e->key_down[k] || e->ids[k]!=note_id)continue;
            for(int g=0;g<groups;++g)if(ages[g]==trk[k].voice.age){
                if(!used[g] || e->unison_model[k].layer>=layers)jv_unison_remove_layer(e,k,0);
                break;
            }
        }
    }
    for(int n=0;n<count;++n){
        int selected=assignments[n];
        if(selected<0){
            int sources[JV_MAX_VOICES],sourceCount=0;
            int sourceGroup=0;
            while(!used[sourceGroup])++sourceGroup;
            uint32_t sourceAge=ages[sourceGroup];
            for(int k=1;k<=JV_MAX_VOICES;++k)
                if(trk[k].voice.active && e->key_down[k] && e->ids[k]==note_id && trk[k].voice.age==sourceAge)
                    sources[sourceCount++]=k;
            uint32_t newAge=++e->age;int first=0;
            for(int j=0;j<sourceCount;++j){
                int dest=0;for(int k=1;k<=JV_MAX_VOICES;++k)if(!trk[k].voice.active){dest=k;break;}
                if(!dest)break;
                jv_copy_voice(e,dest,sources[j]);e->choir[dest].initialized=0;
                e->split_gain[dest]=0;
                trk[dest].voice.age=newAge;if(!first)first=dest;
            }
            if(!first)break;
            ages[groups]=newAge;representatives[groups]=first;selected=groups++;
        }
        used[selected]=1;
        for(int k=1;k<=JV_MAX_VOICES;++k)if(trk[k].voice.active && e->key_down[k] && e->ids[k]==note_id && trk[k].voice.age==ages[selected]){
            voice_t *v=&trk[k].voice;
            if(v->note!=notes[n]){
                v->note=notes[n];
                e->glide_from[k]=e->glide_now[k]=notes[n];
                e->glide_elapsed[k]=e->glide_duration[k]=e->glide_base_duration[k]=0;
            }
        }
        int members[JV_MAX_VOICES],membersCount=0;
        for(int k=1;k<=JV_MAX_VOICES;++k)
            if(trk[k].voice.active && e->key_down[k] && e->ids[k]==note_id && trk[k].voice.age==ages[selected])members[membersCount++]=k;
        if(e->unison_model[members[0]].base_model){
            for(int j=1;j<membersCount;++j){
                int k=members[j], pos=j;
                while(pos>0 && e->unison_model[members[pos-1]].layer>e->unison_model[k].layer){
                    members[pos]=members[pos-1];--pos;
                }
                members[pos]=k;
            }
        }
        while(membersCount<layers){
            int dest=0;for(int k=1;k<=JV_MAX_VOICES;++k)if(!trk[k].voice.active){dest=k;break;}
            if(!dest)break;
            jv_copy_voice(e,dest,members[0]);e->choir[dest].initialized=0;
            trk[dest].voice.history.phase=noise32(&e->noise);e->split_gain[dest]=0;
            e->unison_model[dest].layer=(uint8_t)membersCount;
            members[membersCount++]=dest;
        }
        int sub=0;
        if(e->controls[JV_CTRL_UNISON]>=.5 && e->controls[JV_CTRL_SUB]>=.5 && layers>1)
            sub=layers<4 ? 1:(layers/2<8 ? layers/2:8);
        int sounding_layers=membersCount<layers ? membersCount:layers;
        for(int j=0;j<membersCount;++j){
            int k=members[j];
            e->split_muted[k]=(uint8_t)(j>=layers);
            if(e->controls[JV_CTRL_UNISON]>=.5 && j<layers){
                jv_spread_layers(e,k,j,sounding_layers,sub<sounding_layers ? sub:sounding_layers-1);
                e->unison_voice_gain[k]=fmaxf(.25118864f,1.f/sqrtf((float)layers));
            } else if(j<layers){
                e->octave_offset[k]=0;e->unison_voice_gain[k]=1;e->unison_layers[k]=1;
            }
        }
    }
    for(int g=0;g<groups;++g)if(!used[g])
        for(int k=1;k<=JV_MAX_VOICES;++k)if(trk[k].voice.active && e->key_down[k] && e->ids[k]==note_id && trk[k].voice.age==ages[g]){
                e->split_muted[k]=1;
                if(!e->onset_frames[k])e->split_gain[k]=0;
            }
}

void jv_split_release(jv_engine *e, int note_id)
{
    jv_bind(e);
    int first=1;
    for(int k=1;k<=JV_MAX_VOICES;++k)if(trk[k].voice.active && e->key_down[k] && e->ids[k]==note_id){
        e->key_down[k]=0;
        if(!e->sustain[0])jv_choir_release(e,k,!first);
        first=0;
    }
}
void jv_split_stop(jv_engine *e)
{
    jv_bind(e);
    jv_sustain(e,0,0);
    for(int k=1;k<=JV_MAX_VOICES;++k)if(trk[k].voice.active && trk[k].midi_channel==0){
        e->key_down[k]=0;
        jv_release_slot(e,k);
    }
}

/* A host can stop without delivering the outstanding note-offs. */
void jv_transport_stop(jv_engine *e)
{
    jv_bind(e);
    memset(e->sustain, 0, sizeof e->sustain);
    memset(e->external_keys, 0, sizeof e->external_keys);
    memset(e->pitch_keys, 0, sizeof e->pitch_keys);
    for (int k = 1; k <= JV_MAX_VOICES; ++k) {
        e->key_down[k] = 0;
        jv_release_slot(e, k);
    }
}

void jv_note_off(jv_engine *e, int channel, int note, int note_id)
{
    if(channel<0 || channel>=16)return;
    if(e->speak.count && channel==e->speak_trigger_channel && note==e->speak_trigger_note &&
       (note_id<0 || note_id==e->speak_trigger_id)) {
        jv_speak_stop(e);
        return;
    }
    jv_bind(e);
    if(channel==1 && e->controls[JV_CTRL_MONO]>=.5){
        int match=-1;for(int i=0;i<128;++i){struct jv_mono_key *key=&e->pitch_keys[i];
            if(key->age && key->channel && key->note==note && (note_id<0 || key->id==note_id) && (match<0 || key->age<e->pitch_keys[match].age))match=i;}
        if(match>=0){if(e->sustain[channel])e->pitch_keys[match].channel=0;else e->pitch_keys[match].age=0;return;}
    }
    if(e->controls[JV_CTRL_EXT_INPUT]>=.5){
        int match=-1;
        for(int i=0;i<128;++i){const struct jv_mono_key *key=&e->external_keys[i];
            if(key->age && key->channel==channel && key->note==note && (note_id<0 || key->id==note_id) &&
               (match<0 || key->age<e->external_keys[match].age))match=i;}
        if(match<0)return;
        uint32_t released=e->external_keys[match].age;e->external_keys[match].age=0;
        int slot=jv_ext_voice();
        if(slot && trk[slot].voice.age==released){
            int next=jv_ext_latest_key(e);
            if(next>=0)jv_ext_transfer(e,slot,&e->external_keys[next]);
            else {e->key_down[slot]=0;if(!e->sustain[channel])jv_release_slot(e,slot);}
        }
        return;
    }
    int slot = 0;
    for (int k = 1; k <= JV_MAX_VOICES; ++k) {
        voice_t *v = &trk[k].voice;
        if (v->active && v->gate && e->key_down[k] && v->note == note && trk[k].midi_channel == channel &&
            (note_id < 0 || e->ids[k] == note_id) &&
            (!slot || v->age < trk[slot].voice.age)) slot = k;
    }
    if(slot) {
        uint32_t age=trk[slot].voice.age;
        int first=1,others=0,layers=0;
        for(int k=1;k<=JV_MAX_VOICES;++k)if(jv_note_is_held(e,k)){
            if(k!=slot)++others;
            if(trk[k].voice.age==age)++layers;
        }
        for(int k=1;k<=JV_MAX_VOICES;++k)if(trk[k].voice.active && trk[k].voice.age==age){
            e->key_down[k]=0;
            if(!e->sustain[channel])jv_choir_release(e,k,others && (layers==1 || !first));
            first=0;
        }
    }
}
void jv_panic(jv_engine *e)
{
    jv_bind(e);
    for (int k = 1; k < NTRK; ++k) memset(&trk[k].voice, 0, sizeof trk[k].voice);
    e->speak.count=0;
    memset(e->speak_voice,0,sizeof e->speak_voice);
    e->declick_pending=e->declick_remaining=0;
    memset(e->tail_frames,0,sizeof e->tail_frames);
    memset(e->steal_fades,0,sizeof e->steal_fades);
    if(e->squash_active){ott_dsp_reset(e->squash_left);ott_dsp_reset(e->squash_right);e->squash_active=0;}
    memset(e->vt06_eq,0,sizeof e->vt06_eq);e->vt06_eq_active=0;
    memset(e->vt06hf_eq,0,sizeof e->vt06hf_eq);e->vt06hf_eq_active=0;
    e->last_output[0]=e->last_output[1]=0;
    memset(e->glide_last_valid,0,sizeof e->glide_last_valid);
    memset(e->glide_group,0,sizeof e->glide_group);e->glide_epoch=0;
    memset(e->drain_blocks,0,sizeof e->drain_blocks);
    memset(e->release_level,0,sizeof e->release_level);
    memset(e->sustain,0,sizeof e->sustain);
    memset(e->key_down,0,sizeof e->key_down);
    memset(e->choir_release_blocks,0,sizeof e->choir_release_blocks);
    memset(e->external_keys,0,sizeof e->external_keys);
    memset(e->pitch_keys,0,sizeof e->pitch_keys);
}
#include "engine/speak_2/SpeakRuntime.h"

/* Both chips receive commands from the audible reader, including delayed Choir
 * voices. A SPEAK release tail holds its last command after the plan ends. */
typedef struct { uint32_t id, samples; unsigned phone; int pause; } jv_phone_event;
/* A stop charges its voice or noise drive under closure. The open pause
 * command releases that stored excitation, then lets the DAC decay. Burst
 * and aspiration share this strobe, including before a final release tail. */
static int jv_chip_command_part(int profile, const sing_t *s, unsigned phone, unsigned stage)
{
    if (profile==JV_VTRX_SV01) return sc01_write_for(s,phone,stage);
    return sc02_stop_release(phone,stage) || (PHON[phone].cls==PC_AFF && stage!=0);
}
static int jv_phone_event_at(const jv_engine *e, int k, const sing_t *s, int profile,
                            jv_phone_event *out)
{
    unsigned phone=sing_phon(s);
    if (e->speak_voice[k]) {
        const jv_speak_plan *p=&e->speak;
        if (!p->count || trk[k].voice.age!=p->age) return 0;
        const jv_speak_event *ev=&p->events[p->index];
        unsigned first=p->index, last=first;
        int part=jv_chip_command_part(profile,s,ev->phone,ev->stage);
        while (first && !p->events[first-1].phone_end &&
               jv_chip_command_part(profile,s,ev->phone,p->events[first-1].stage)==part) --first;
        while (last+1<p->count && !p->events[last].phone_end &&
               jv_chip_command_part(profile,s,ev->phone,p->events[last+1].stage)==part) ++last;
        uint32_t start=first ? p->events[first-1].end : 0;
        *out=(jv_phone_event){p->event_base+first,(p->events[last].end-start)*CTL,ev->phone,ev->pause};
    } else {
        uint32_t id=((uint32_t)s->gen<<24) | ((uint32_t)s->nsy<<8) | s->i;
        *out=(jv_phone_event){id,s->tb*CTL,phone,0};
        /* Only look ahead on a new strobe. */
        int new_phone;
        if(profile==JV_VTRX_SV02) {
            const sc02_voice *v=&e->sv02[k][0];
            new_phone=!v->initialized || v->command.id!=id || v->command.code!=sc02_phone_for(s,phone);
        } else {
            const vtrx_voice *v=&e->votrax[k][0];
            new_phone=v->profile!=JV_VTRX_SV01 || v->sc01.chip.command.id!=id ||
                      v->sc01.chip.command.code!=(sc01_write_for(s,phone,s->st)&63);
        }
        if (new_phone && s->tb && (PHON[phone].cls==PC_PLO || PHON[phone].cls==PC_AFF)) {
            int part=jv_chip_command_part(profile,s,phone,s->st);
            sing_t next=*s;
            do {
                unsigned stage=next.st;
                phoneme_clock_advance(&next,s->jv_word_lang);
                if (next.i!=s->i || next.st<=stage || jv_chip_command_part(profile,s,phone,next.st)!=part) break;
                out->samples+=next.tb*CTL;
            } while (next.st<2);
        }
    }
    return 1;
}

int jv_active(jv_engine *e)
{
    jv_bind(e);
    int n = 0;
    for (int k = 1; k < NTRK; ++k) n += trk[k].voice.active && (k<=JV_MAX_VOICES || !e->tail_frames[k]);
    return n;
}
unsigned jv_position(jv_engine *e){jv_bind(e);return sing[0].nsy;}
int jv_word_span(jv_engine *e,unsigned *start,unsigned *end){
    if(!e || !start || !end)return 0;jv_bind(e);
    const sing_t *s=&sing[0];if(!s->live || !s->tl || s->mel)return 0;
    *start=s->to;*end=(unsigned)s->to+s->tl;return 1;
}
void jv_render_carriers(jv_engine *e,const float *input_l,const float *input_r,
                        const float *hf_input_l,const float *hf_input_r,float *left,float *right)
{
    jv_bind(e);
    ++e->choir_clock;
    float mix_l[CTL]={0},mix_r[CTL]={0};
    float hf_l[CTL]={0},hf_r[CTL]={0};
    float vt06_l[CTL]={0},vt06_r[CTL]={0};
    int hf_present=0, vt06_present=0;
    const float zero[CTL]={0};
    const int panel_external=e->controls[JV_CTRL_EXT_INPUT]>=.5;
    float target_gain=e->master_gain,previous_gain=e->mix_gain;
    for(int ch=0;ch<16;++ch){
        e->bend[ch]+=(e->bend_target[ch]-e->bend[ch])*.2;
        e->mod_wheel[ch]+=(e->mod_target[ch]-e->mod_wheel[ch])*.2;
        if(fabs(e->mod_wheel[ch]-e->mod_target[ch])<1e-9)e->mod_wheel[ch]=e->mod_target[ch];
    }
    /* Shared clocks align voices; per-LFO decoupling offsets their phases. */
    for(int lfo=0;lfo<JV_MOD_LFOS;++lfo){
        double hz=e->modulation.lfo[lfo].rate*(e->modulation.lfo[lfo].sync ? e->mod_tempo/60.0:1.0);
        e->lfo_shared_phase[lfo]+=hz*CTL/FS;
        e->lfo_shared_phase[lfo]-=floor(e->lfo_shared_phase[lfo]);
    }
    e->mod_phase=e->lfo_shared_phase[0];
    double mod_squash_sum=0;int mod_squash_count=0;
    float globalModTarget=1,globalRingTarget=0,globalRingWave[CTL]={0};
    uint32_t globalModAge=0;int globalModPicked=0;
    sing_block(&trk[0]); /* silent cursor follows articulation timing between notes */
    speak_clock(e);
    const uint32_t osc_gain=smooth_osc_gain(&e->osc_gain,e->osc_gain_target);
    const uint32_t vs6_osc_gain=smooth_osc_gain(&e->vs6_osc_gain,e->vs6_osc_gain_target);
    const float panel_divide = (float)e->controls[JV_CTRL_DIVIDE];
    const jv_divide_levels shared_divide = jv_divide_targets(panel_divide);
    int pitch_override=-1;uint32_t pitch_age=0;
    if(e->controls[JV_CTRL_MONO]>=.5)for(int i=0;i<128;++i)if(e->pitch_keys[i].age>pitch_age){pitch_age=e->pitch_keys[i].age;pitch_override=e->pitch_keys[i].note;}
    int choir_leader=0;
    if(jv_dynamic_control(e,JV_CTRL_CHOIR)>0)for(int k=1;k<=JV_MAX_VOICES;++k)if(trk[k].voice.active &&
        (!choir_leader || trk[k].voice.age<trk[choir_leader].voice.age))choir_leader=k;
    for (int k = 1; k <= e->last_slot; ++k) {
        voice_slot *t = &trk[k];
        voice_t *v = &t->voice;
        if (!v->active) continue;
        const int replacementTail=k>JV_MAX_VOICES && e->tail_frames[k]>0;
        if(e->choir_release_blocks[k] && !e->sustain[t->midi_channel&15] &&
           (jv_dynamic_control(e,JV_CTRL_CHOIR)<=0 || --e->choir_release_blocks[k]==0))
            jv_release_slot(e,k);
        double voice_values[JV_CONTROL_COUNT];double *voice_controls=e->controls;
        double pitch_mod=0,audio_track_mod=0;
        float voiceTuning=e->modulation.tuning,voiceFormant=e->modulation.formant_adjust;
        float ringDepth=0,globalRing=0,voiceLevelOffset=0,voiceEnvelope=1,voicePanOffset=0,pwmOffset=0,ringAmp=0,ringPhase=0,ringHz=0,ringElapsed=0;
        int voiceEnvelopeReleasing=0,voiceEnvelopeFinished=0;
        int ringWave=JV_MW_SINE;
        int channel=t->midi_channel&15;
        if(e->route_count){
            e->settings_modulated=1;
            memcpy(voice_values,e->controls,sizeof voice_values);voice_controls=voice_values;
            double offsets[JV_CONTROL_COUNT]={0};
            float sources[JV_MS_COUNT];
            float phaseOffset[JV_MOD_LFOS];
            jv_lfo_config lfos[JV_MOD_LFOS];
            jv_env_config envs[JV_MOD_ENVS];
            memcpy(lfos,e->modulation.lfo,sizeof lfos);
            memcpy(envs,e->modulation.env,sizeof envs);
            float *previous=e->matrix_parameter_offsets[k],nextParameters[JV_MOD_PARAMETERS]={0};
            for(int lfo=0;lfo<JV_MOD_LFOS;++lfo){
                int b=lfo<2 ? 24+lfo*5:42;
                if(previous[b]!=0){float n=jv_mod_clamp(e->modulation.parameters[b]+previous[b],0,1);
                    if(lfo==2 && lfos[lfo].audio_rate)lfos[lfo].rate=20*powf(400,n);
                    else if(lfos[lfo].sync){static const float rates[]={.0625f,.125f,.25f,1.f/3,.5f,2.f/3,.75f,1,4.f/3,1.5f,2,8.f/3,3,4,16.f/3,6,8,32.f/3,12,16,24};lfos[lfo].rate=rates[(int)(n*20+.5f)];}
                    else lfos[lfo].rate=.01f+19.99f*n;}
                for(int field=3;field<=4;++field)if(previous[b+field]!=0){float n=jv_mod_clamp(e->modulation.parameters[b+field]+previous[b+field],0,1);
                    if(field==3)lfos[lfo].delay=n*n*10;else lfos[lfo].fade=n*n*10;}
            }
            for(int env=0;env<JV_MOD_ENVS;++env){int b=34+env*4;
                for(int field=0;field<4;++field)if(previous[b+field]!=0){float n=jv_mod_clamp(e->modulation.parameters[b+field]+previous[b+field],0,1);
                    if(field==0)envs[env].attack=n*n*10;else if(field==1)envs[env].decay=n*n*10;else if(field==2)envs[env].sustain=n;else envs[env].release=n*n*10;}}
            if(previous[47]!=0)voiceTuning=440*powf(2,(2*jv_mod_clamp(e->modulation.parameters[47]+previous[47],0,1)-1)/12);
            if(previous[56]!=0)voiceFormant=2*jv_mod_clamp(e->modulation.parameters[56]+previous[56],0,1)-1;
            for(int lfo=0;lfo<JV_MOD_LFOS;++lfo){
                float decouple=e->modulation.lfo_decouple[lfo];
                decouple=jv_mod_clamp(decouple+e->matrix_parameter_offsets[k][51+lfo],0,1);
                phaseOffset[lfo]=(float)e->mod_offset[k]*decouple;
                if(phaseOffset[lfo]!=0)e->mod_voice[k].phase[lfo]=fmodf(e->mod_voice[k].phase[lfo]+phaseOffset[lfo],1.0f);
                lfos[lfo].rate=jv_mod_drift_rate(&lfos[lfo],decouple,e->mod_voice[k].elapsed,(float)e->mod_offset[k],lfo);
            }
            if(lfos[2].audio_rate){
                if(lfos[2].keytrack){double key=v->note+e->octave_offset[k]+e->bend[channel]*jv_bend_range(voice_controls[JV_CTRL_PITCH_BEND_RANGE]);
                    lfos[2].rate=(float)fmin(18000.0,lfos[2].rate*pow(2.0,(key-69)/12));}
                ringPhase=e->mod_voice[k].phase[2];ringHz=lfos[2].rate;
                ringElapsed=e->mod_voice[k].elapsed;ringWave=lfos[2].waveform;
            }
            jv_mod_tick(&e->mod_voice[k],lfos,envs,(float)CTL/FS,(float)e->mod_tempo,
                (float)e->mod_wheel[channel],(float)e->expression[channel],(float)e->bend[channel],fmaxf((float)e->aftertouch[channel],e->poly_pressure[k]),sources);
            for(int lfo=0;lfo<JV_MOD_LFOS;++lfo)if(phaseOffset[lfo]!=0)
                e->mod_voice[k].phase[lfo]=fmodf(e->mod_voice[k].phase[lfo]-phaseOffset[lfo]+1.0f,1.0f);
            // Resolve LFO amplitude modulation before applying LFO routes.
            float lfoGain[JV_MOD_LFOS];
            for(int i=0;i<JV_MOD_LFOS;++i)lfoGain[i]=e->modulation.lfo_amp[i]+previous[48+i];
            for(int s=0;s<e->gain_route_count;++s){
                const jv_mod_slot *slot=&e->modulation.slots[e->gain_routes[s]];
                int lfo=slot->destination-(JV_CONTROL_COUNT+2);
                lfoGain[lfo]+=slot->amount*sources[slot->source];
            }
            ringAmp=jv_mod_clamp(lfoGain[2],0,1);
            sources[JV_MS_LFO1]*=jv_mod_clamp(lfoGain[0],0,1);
            sources[JV_MS_LFO2]*=jv_mod_clamp(lfoGain[1],0,1);
            sources[JV_MS_LFO3]*=jv_mod_clamp(lfoGain[2],0,1);
            for(int s=0;s<e->route_count;++s){
                const jv_mod_slot *slot=&e->modulation.slots[e->routes[s]];
                /* Audio Level is control 14; at audio rate this route becomes ring modulation. */
                if(lfos[2].audio_rate && slot->source==JV_MS_LFO3 && slot->destination==JV_CTRL_MASTER_VOLUME+1){globalRing+=slot->amount;continue;}
                if(lfos[2].audio_rate && slot->source==JV_MS_LFO3 && slot->destination==JV_CONTROL_COUNT+5){ringDepth+=slot->amount;continue;}
                double amount=slot->amount*sources[slot->source];
                int parameter=slot->destination-(JV_CONTROL_COUNT+9);
                if(parameter>=0 && parameter<JV_MOD_PARAMETERS){nextParameters[parameter]+=(float)amount;continue;}
                if(lfos[2].audio_rate && slot->source==JV_MS_LFO3 && slot->destination==JV_CTRL_FORMANT_TRACK+1){audio_track_mod+=amount;continue;}
                if(slot->destination==JV_CONTROL_COUNT+5){
                    if(slot->source>=JV_MS_ENV1 && slot->source<=JV_MS_ENV2){
                        float depth=jv_mod_clamp(fabsf(slot->amount),0,1),env=sources[slot->source];
                        voiceEnvelope*=depth*(slot->amount>0 ? env:1-env);
                        if(slot->amount>0 && e->mod_voice[k].env[slot->source-JV_MS_ENV1].stage==4)voiceEnvelopeReleasing=1;
                        if(slot->amount>=1 && e->mod_voice[k].env[slot->source-JV_MS_ENV1].stage==0)voiceEnvelopeFinished=1;
                    }else if(slot->source==JV_MS_WHEEL){
                        float depth=jv_mod_clamp(fabsf(slot->amount),0,1);
                        float wheel=jv_mod_clamp(sources[slot->source],0,1);
                        voiceEnvelope*=depth*(slot->amount>0 ? wheel:1-wheel);
                    }else voiceLevelOffset+=(float)amount;
                    continue;
                }
                if(slot->destination==JV_CONTROL_COUNT+6){voicePanOffset+=(float)amount;continue;}
                if(slot->destination==JV_CONTROL_COUNT+7){pwmOffset+=(float)amount;continue;}
                if(slot->destination==JV_CONTROL_COUNT+1)pitch_mod+=amount*12;
                else if(slot->destination==JV_CONTROL_COUNT+8)pitch_mod+=amount*24;
                else if(slot->destination>0 && slot->destination<=JV_CONTROL_COUNT){
                    int id=slot->destination-1;
                    /* Speech Rate's displayed direction is inverse to the
                     * firmware's consonant-duration parameter. */
                    offsets[id]+=id==JV_CTRL_SPEECH_RATE ? -amount:amount;
                }
            }
            memcpy(previous,nextParameters,sizeof nextParameters);
            if(k<=JV_MAX_VOICES && (!globalModPicked || v->age>=globalModAge)){e->matrix_global_offsets[0]=(float)offsets[JV_CTRL_VOICES];e->matrix_global_offsets[1]=(float)offsets[JV_CTRL_CHOIR];memcpy(e->matrix_global_sources,sources,sizeof sources);}
            for(int i=0;i<JV_CONTROL_COUNT;++i)if(offsets[i]!=0)voice_controls[i]=fmax(0,fmin(1,voice_controls[i]+offsets[i]));
            for (int i = 0; i <= JV_CTRL_ARTIC; ++i)
                set_voice_control(&t->settings, i, voice_controls[i]);
        }
        /* Track retunes a cascade of resonators once per 64-sample block.
         * An audio-rate LFO can otherwise jump across octaves between blocks,
         * exciting the filters and producing sharp, near-full-scale bursts.
         * Limit only this route to about one semitone either side and smooth
         * its transitions; normal Track, slower routes and audio-rate level
         * modulation retain their original behaviour. */
        if(audio_track_mod!=0 || e->lfo3_track_smooth[k]!=0){
            double distance=fabs((double)v->note+e->octave_offset[k]-60);
            if(e->glide_elapsed[k]<e->glide_duration[k])
                distance=fmax(distance,fabs(e->glide_from[k]+e->octave_offset[k]-60));
            distance+=fabs(e->bend[channel]*jv_bend_range(voice_controls[JV_CTRL_PITCH_BEND_RANGE]))+fabs(pitch_mod);
            /* High Shift and Q magnify the resonators' response, so reduce
             * the fast modulation depth progressively at those extremes. */
            double safety=1.0+fmax(0,voice_controls[JV_CTRL_SHIFT]-17.0/24)*8+fmax(0,voice_controls[JV_CTRL_RESONANCE]-72.0/127)*3;
            float limit=(float)fmin(1.0,1.0/(safety*fmax(1.0,1.528*distance)));
            float target=limit*jv_mod_clamp((float)audio_track_mod,-1,1);
            float smooth=e->lfo3_track_smooth[k]+.35f*(target-e->lfo3_track_smooth[k]);
            if(target==0 && fabsf(smooth)<1e-7f)smooth=0;
            e->lfo3_track_smooth[k]=smooth;
            if(voice_controls==e->controls){memcpy(voice_values,e->controls,sizeof voice_values);voice_controls=voice_values;}
            voice_controls[JV_CTRL_FORMANT_TRACK]=fmax(0,fmin(1,voice_controls[JV_CTRL_FORMANT_TRACK]+smooth));
        }
        jv_control_values=voice_controls;
        float choir_timbre_target=jv_mod_clamp((float)jv_dynamic_control(e,JV_CTRL_CHOIR)/.3f,0,1);
        choir_timbre_target=1-(1-choir_timbre_target)*(1-choir_timbre_target);
        e->choir_timbre_amount[k]+=.2f*(choir_timbre_target-e->choir_timbre_amount[k]);
        float choir_timbre=e->choir_timbre_amount[k];
        if(choir_timbre_target==0 && choir_timbre<.000001f)e->choir_timbre_amount[k]=choir_timbre=0;
        for(int j=0;j<3;++j)jv_choir_formant_q16[j]=(int32_t)(65536*.03f*choir_timbre*e->choir_timbre[k][j]);
        float hiss_target=(float)voice_controls[JV_CTRL_HISS];
        e->hiss_smooth[k]+=.15f*(hiss_target-e->hiss_smooth[k]);
        if(hiss_target==.5f && fabsf(e->hiss_smooth[k]-.5f)<.000001f)e->hiss_smooth[k]=.5f;
        jv_hiss_ratio_q16=e->hiss_smooth[k]==.5f ? 65536u:(uint32_t)lround(65536*pow(2.0,2*e->hiss_smooth[k]-1));
        jv_hiss_ratio_q16=(uint32_t)(jv_hiss_ratio_q16*(1+.05f*choir_timbre*e->choir_timbre[k][3]));
        const unsigned speech=e->speak_voice[k];
        const struct jv_unison_voice mixed=e->unison_model[k];
        if(speech || mixed.base_model) {
            if(voice_controls==e->controls) {
                memcpy(voice_values,e->controls,sizeof voice_values);
                voice_controls=voice_values;
            }
            voice_controls[JV_CTRL_VTRX]=jv_vtrx_normalized(mixed.base_model ? mixed.base_model-1 : speech-1);
            jv_control_values=voice_controls;
        }
        if(speech) {
            set_consonant_timing(t,&sing_io[k],0);
            sy_tick(t,&sing[k],sing[k].jv_word_lang);
        } else sing_block(t);
        sing_t logical;formant_transition logical_smooth;
        int choir_delayed=!speech && jv_choir_prepare(e,k,choir_leader,&logical,&logical_smooth);
        const sing_t *articulation=sing_view(t);
        jv_lyric_route route=sy_sounding_route(articulation);
        struct jv_render_route previous=e->rendered[k];
        int model=mixed.base_model ? jv_unison_layer_model(mixed.base_model-1,mixed.layer) :
                                    jv_vtrx_index(voice_controls[JV_CTRL_VTRX]);
        int profile=jv_route_model(route,model);
        int external=jv_route_external(route,panel_external);
        /* Avoid a discontinuity at the input of either VS-6 output EQ. Finish one block with its live
         * oscillator, filters and carrier before draining the shared EQ.
         * Explicit lyric tags take effect at their scheduled phoneme boundary. */
        const int panel_route=!previous.tags.model && !route.model;
        const int fade_out_eq=panel_route && jv_is_vs6(previous.model-1) &&
                              profile!=previous.model-1 && !previous.eq_faded;
        if(fade_out_eq) {
            profile=previous.model-1;
            route=previous.tags;
            external=previous.external;
        }
        if(route.model || fade_out_eq || mixed.base_model) {
            if(voice_controls==e->controls) {
                memcpy(voice_values,e->controls,sizeof voice_values);
                voice_controls=voice_values;
            }
            voice_controls[JV_CTRL_VTRX]=jv_vtrx_normalized(profile);
            jv_control_values=voice_controls;
        }
        if(previous.model) {
            if(previous.model!=profile+1) {
                e->votrax[k][0].profile=e->votrax[k][1].profile=0;
                e->sv02[k][0].initialized=e->sv02[k][1].initialized=0;
                if(!previous.eq_faded)e->declick_pending=1;
            }
            if(previous.eq_faded || (panel_route && previous.model!=profile+1 && jv_is_vs6(profile))) {
                e->onset_frames[k]=0;
                e->onset_length[k]=JV_TAIL_FRAMES;
            }
            if(previous.external!=external) {
                if(external) {
                    /* Both channels start from the same sounding tract, whether
                     * the sidechain was selected on the panel or in the lyrics. */
                    e->sv02[k][1]=e->sv02[k][0];
                    e->votrax[k][1]=e->votrax[k][0];
                    e->edge_presence_state[k][1]=e->edge_presence_state[k][0];
                }
                e->declick_pending=1;
            }
        }
        e->rendered[k]=(struct jv_render_route){(uint8_t)(profile+1),(uint8_t)external,route,(uint8_t)fade_out_eq};
        int32_t amp=e->envelope[k], next=amp;
        if (v->gate) {
            next=amp+(32700-amp+3)/4;
        } else {
            /* Finish timed MIDI articulation before starting Release. */
            int articulating=!speech && articulation->cdon && articulation->tb;
            if (voiceEnvelopeReleasing) {
                next=e->release_level[k];
            } else if (!articulating && !(choir_delayed && e->choir[k].count)) {
                uint32_t rel=release_decay[(uint32_t)(voice_controls[JV_CTRL_RELEASE]*127+.5)];
                next=amp-(int32_t)(((uint32_t)amp*rel+65535u)>>16);
                if (next<8) next=0;
            }
        }
        e->envelope[k]=next;
        int old_fric_freq=e->fric_freq[k],old_fric_bw=e->fric_bandwidth[k];
        int fric_weight=clamp(articulation->gf*16,0,32767);
        int new_fric_freq=clamp((int)jv_hiss_scale((uint32_t)clamp(articulation->ff,200,7600),fric_weight),200,7600);
        int new_fric_bw=clamp((int)jv_hiss_scale((uint32_t)clamp(articulation->fb,50,5000),fric_weight),50,5000);
        float fric_before=e->fric_noise_level[k],fric_after=fric_before;
        if(old_fric_freq>0 && old_fric_bw>0)
            fric_after=jv_fric_transition(fric_before,new_fric_freq-old_fric_freq,new_fric_bw-old_fric_bw);
        e->fric_freq[k]=(int16_t)new_fric_freq;e->fric_bandwidth[k]=(int16_t)new_fric_bw;e->fric_noise_level[k]=fric_after;
        float fric_gain[CTL];
        jv_fric_noise_gain = NULL;
        if (fric_before != 1.f || fric_after != 1.f) {
            for (int i = 0; i < CTL; ++i)
                fric_gain[i] = fric_before + (fric_after - fric_before) * (i + 1) / CTL;
            jv_fric_noise_gain = fric_gain;
        }
        vmod_t m = {0};
        float divide = (float)voice_controls[JV_CTRL_DIVIDE];
        const jv_divide_state *intervals = &e->divide[k];
        jv_divide_levels modulated_divide;
        if (divide != panel_divide) {
            modulated_divide = jv_divide_targets(divide);
            m.divide = &modulated_divide;
        } else if (divide != .5f || intervals->amount || intervals->upper || intervals->fifth) {
            m.divide = &shared_divide;
        }
        m.unison_layers=e->unison_layers[k];
        if(mixed.base_model && !route.model && profile==JV_VTRX_SV02){
            m.unison_layers=0;
            for(int layer=0;layer<e->unison_layers[k];layer+=JV_UNISON_MODEL_GROUP)
                if(jv_unison_layer_model(mixed.base_model-1,layer)==profile)
                    m.unison_layers+=clamp(e->unison_layers[k]-layer,0,JV_UNISON_MODEL_GROUP);
        }
        m.output_nyquist = e->output_nyquist;
        m.flat_pitch=speech && !e->speak_human;
        double played=v->note;
        if(e->route_count && e->glide_elapsed[k]<e->glide_duration[k]){
            double old=e->controls[JV_CTRL_GLIDE],now=voice_controls[JV_CTRL_GLIDE];
            double ratio=old>1e-6 ? now*now/(old*old):1;
            if(e->controls[JV_CTRL_UNISON]>=.5)ratio*=pow(4.0,e->detune_position[k]*(voice_controls[JV_CTRL_SWARM]-e->controls[JV_CTRL_SWARM]));
            e->glide_duration[k]=(uint32_t)fmin(FS*10.0,fmax(1,e->glide_base_duration[k]*ratio));
        } else if(!e->route_count && e->glide_elapsed[k]<e->glide_duration[k])e->glide_duration[k]=e->glide_base_duration[k];
        if(e->glide_elapsed[k]<e->glide_duration[k]){
            double phase=(double)e->glide_elapsed[k]/e->glide_duration[k];
            played=e->glide_from[k]+(v->note-e->glide_from[k])*phase;
            e->glide_elapsed[k]=e->glide_elapsed[k]+CTL<e->glide_duration[k] ? e->glide_elapsed[k]+CTL:e->glide_duration[k];
        }
        e->glide_now[k]=played;
        if(!speech && pitch_override>=0)played=pitch_override;
        played+=e->octave_offset[k]+e->modulation.transpose;
        int32_t pitch16=clamp((int32_t)floor(played*16),0,2047);
        m.inc = pitch_inc((uint32_t)pitch16);
        e->mod_pitch[k]+=(pitch_mod-e->mod_pitch[k])*.2;
        double bend=e->bend[channel]*jv_bend_range(voice_controls[JV_CTRL_PITCH_BEND_RANGE])+e->mod_pitch[k];
        int phrase=speech && e->speak.count && v->age==e->speak.age;
        double inflection=phrase && !external ? e->speak_pitch : 0.;
        double tuning=voiceTuning>0 ? voiceTuning/440.0:1.0;
        double octaves=(inflection+bend+played-pitch16/16.0)/12+e->detune_position[k]*voice_controls[JV_CTRL_DETUNE]*100/1200;
        double ratio=octaves==0 ? tuning : tuning*pow(2.0,octaves);
        m.inc=(uint32_t)fmin(m.inc*ratio,2147483647.0);
        m.pitch16 = clamp((int)floor((played+bend)*16+.5),0,2047);
        m.amp0 = amp * v->vel / 127;
        m.amp1 = next * v->vel / 127;
        if (speech && !v->gate && voiceEnvelopeFinished) m.amp1=0;
        float drive[CTL];
        int level=e->release_level[k];
        if (!speech && !v->gate && level>0) {
            /* Keep the note's output gain. Only new excitation follows the
             * release ramp, so energy already in the tract can ring out. */
            m.amp0=m.amp1=level*v->vel/127;
            if (amp == 0 && next == 0) {
                m.release_drive = silent_release_drive;
            } else if (amp<level || next<level) {
                float start=(float)amp/level, step=(float)(next-amp)/(level*CTL);
                for (int i=0;i<CTL;++i) drive[i]=start+step*i;
                m.release_drive=drive;
            }
        }
        /* At zero drive the tract can still ring. A quiet block schedules a
         * final output ramp; slow poles and fixed-point residue get a 250 ms bound. */
        enum { drain_limit=FS/(4*CTL) };
        unsigned drain=0;
        if (!speech && !v->gate && !next) {
            drain=++e->drain_blocks[k];
            if (drain==drain_limit) m.amp1=0;
        }
        m.shape = 64 << 8;
        int32_t mono[CTL]={0},mono_r[CTL]={0};
        jv_formant_offset16=(int32_t)lround(e->formant_offset16[k]*voice_controls[JV_CTRL_BLOOM]);
        jv_formant_adjust_q16=voiceFormant==0 ? 0:(uint32_t)lround(65536.0*pow(2.0,voiceFormant/12));
        e->zerfall_smooth[k]+=.25f*((float)voice_controls[JV_CTRL_ZERFALL]-e->zerfall_smooth[k]);
        if(fabsf(e->zerfall_smooth[k]-.5f)<.000001f && voice_controls[JV_CTRL_ZERFALL]==.5)e->zerfall_smooth[k]=.5f;
        jv_zerfall_amount=e->zerfall_smooth[k];
        jv_grain=&e->grain[k];jv_divide=&e->divide[k];jv_grain_prepare(jv_grain,(float)voice_controls[JV_CTRL_GRAIN]);jv_grain_state grain_before;
        if (external) grain_before=*jv_grain;
        jv_carrier_shape=&e->carrier_shape[k];jv_pwm_smooth=&e->pwm_smooth[k];jv_pwm_target=jv_mod_clamp(pwmOffset,-1,1);
        /* Route by the voice's actual renderer: old SPEAK tails can retain
         * VT06HF while the current phrase is already using another model. */
        int hf=profile==JV_VTRX_VT06HF;
        const float *carrier_l=hf ? hf_input_l : input_l, *carrier_r=hf ? hf_input_r : input_r;
        jv_carrier=external ? (carrier_l ? carrier_l:zero):NULL;
        int vt06=profile==JV_VTRX_VT06;
        float *bus_l=hf ? hf_l : vt06 ? vt06_l : mix_l;
        float *bus_r=hf ? hf_r : vt06 ? vt06_r : mix_r;
        vt06_present|=vt06;
        hf_present|=hf;
        /* Give the VTRX tracts +12 dB; the original tract retains +18 dB. */
        jv_external_scale = 12000.f * (profile ? 3.981071706f : 7.943282347f);
        int available = jv_voice_available(profile);
        int chip_renderer = profile!=JV_VTRX_OFF;
        sc01_command cmd01, *command=NULL;
        sc02_command cmd02, *command02=NULL;
        jv_phone_event event;
        if (available && profile==JV_VTRX_SV01 && jv_phone_event_at(e,k,articulation,profile,&event)) {
            uint8_t byte=event.pause ? SC01_PA0 : sc01_write_for(articulation,event.phone,articulation->st);
            cmd01=(sc01_command){event.id,event.samples,byte&63,byte>>6};
            if (!event.pause && articulation->repeat_index && articulation->i<articulation->np &&
                articulation->native[articulation->i].entry==REPEAT_SC01) {
                cmd01.samples=articulation->repeat_blocks*CTL;
                cmd01.repeat_index=articulation->repeat_index;
            }
            command=&cmd01;
        } else if (available && profile==JV_VTRX_SV02 && jv_phone_event_at(e,k,articulation,profile,&event)) {
            native_span span={0};
            unsigned blocks=articulation->native_blocks, age=articulation->native_age;
            if (speech) {
                const jv_speak_plan *plan=&e->speak;
                span=plan->events[plan->index].native;
                blocks=event.samples/CTL;
                unsigned start=plan->index ? plan->events[plan->index-1].end : 0;
                age=plan->block-start-1;
            } else if (articulation->i<articulation->np) {
                span=articulation->native[articulation->i];
            }
            cmd02=span.entry==REPEAT_SSI && !event.pause ? sc02_repeat_command(span,event.id,blocks,age) :
                  sc02_phone_command(articulation,event.pause ? PH_SIL : event.phone,event.id,event.samples);
            cmd02.quick_attack = !speech && !previous.model && !e->old_attack_sv02 &&
                                 !cmd02.native && !event.pause && ph_vowel(event.phone);
            command02=&cmd02;
        }
        jv_osc_gain_q15=jv_is_vs6(profile) ? vs6_osc_gain : osc_gain;
        float renderer_gain=jv_renderer_gain[profile];
        if(jv_is_vs6(profile) && !external) renderer_gain*=1.9952623f; /* +6 dB post-Edge */
        float chip_l[CTL],chip_r[CTL];
        /* Both external VOICE channels start from the same noise and bypass
         * weights. Only the left pass advances the engine and slot state. */
        int32_t right_noise = e->noise, right_wet[3];
        if (!available) memset(chip_l,0,sizeof chip_l);
        else if(profile==JV_VTRX_SV02)sc02_render(&e->sv02[k][0],command02,t,v,articulation,&m,jv_carrier,chip_l,CTL);
        else if(chip_renderer)vtrx_render(&e->votrax[k][0],profile,command,t,v,articulation,&m,jv_carrier,chip_l);
        else {
            if (external) memcpy(right_wet, e->formant_wet[k], sizeof right_wet);
            formant_word_render(t, v, mono, CTL, &m, &e->noise, e->formant_wet[k]);
        }
        if(external){
            voice_t right = *v;
            right.history = e->right_history[k];
            jv_grain_state grain_after=*jv_grain;
            *jv_grain=grain_before;
            jv_carrier=carrier_r ? carrier_r:zero;
            if (!available) memset(chip_r,0,sizeof chip_r);
            else if(profile==JV_VTRX_SV02)sc02_render(&e->sv02[k][1],command02,t,&right,articulation,&m,jv_carrier,chip_r,CTL);
            else if(chip_renderer)vtrx_render(&e->votrax[k][1],profile,command,t,&right,articulation,&m,jv_carrier,chip_r);
            else formant_word_render(t, &right, mono_r, CTL, &m, &right_noise, right_wet);
            *jv_grain=grain_after;
            e->right_history[k] = right.history;
        }else{
            e->right_history[k] = v->history;
        }
        float pan0=e->pan_current[k],pan1=jv_mod_clamp(e->pan_position[k]*(float)voice_controls[JV_CTRL_IMAGE]+voicePanOffset,-1,1);
        int pickGlobal=k<=JV_MAX_VOICES && (!globalModPicked || v->age>=globalModAge);
        if(pickGlobal){globalModPicked=1;globalModAge=v->age;
            double delta=voice_controls[JV_CTRL_MASTER_VOLUME]-e->controls[JV_CTRL_MASTER_VOLUME];
            globalModTarget=delta==0 ? 1:(float)pow(10,delta*72/20);
            globalRingTarget=jv_mod_clamp(globalRing,-1,1);}
        float voiceLevel=jv_mod_clamp(1+voiceLevelOffset,0,1);
        float mod_level=(voiceLevel<1 ? (float)pow(10,(voiceLevel-1)*72/20):1)*voiceEnvelope;
        if (phrase) mod_level*=e->speak_gain;
        float previous_mod_level=e->mod_level_current[k];
        /* Crossfade changes to Edge across a block to avoid zipper noise.
         * The stages act per voice and precede panning and unison gain. */
        float edge_low=e->edge_low_mix[k],edge_clip=e->edge_clip_mix[k];
        float edge_low_target=jv_mod_clamp((.2f-(float)voice_controls[JV_CTRL_BUZZ])*5,0,1);
        float edge_clip_target=jv_mod_clamp(((float)voice_controls[JV_CTRL_BUZZ]-.5f)*2,0,1);
        int edge_low_active=edge_low>0 || edge_low_target>0;
        int edge_clip_active=edge_clip>0 || edge_clip_target>0;
        float edge_low_step=(edge_low_target-edge_low)/CTL,edge_clip_step=(edge_clip_target-edge_clip)/CTL;
        float edge_l=e->edge_low_state[k][0],edge_r=e->edge_low_state[k][1];
        float presence_l=e->edge_presence_state[k][0],presence_r=e->edge_presence_state[k][1];
        float *hf_clip_l = hf ? e->votrax[k][0].vs6.hf_clip_residual : NULL;
        float *hf_clip_r = hf && e->votrax[k][1].profile == JV_VTRX_VT06HF
                         ? e->votrax[k][1].vs6.hf_clip_residual : NULL;
        unsigned onset=e->onset_frames[k],onset_length=e->onset_length[k] ? e->onset_length[k]:JV_ONSET_FRAMES;
        ringDepth=jv_mod_clamp(ringDepth,-1,1);
        float ringBefore=e->ring_depth_current[k];
        int voiceRingActive=ringDepth!=0 || ringBefore!=0;
        int ringActive=voiceRingActive || (pickGlobal && globalRing!=0);
        float rs=0,rc=1,rsStep=0,rcStep=1,phase=ringPhase,inc=ringHz/FS;
        if(ringActive && ringWave==JV_MW_SINE){float angle=ringPhase*6.28318530718f,step=inc*6.28318530718f;
            rs=sinf(angle);rc=cosf(angle);rsStep=sinf(step);rcStep=cosf(step);}
        float splitGain=e->split_gain[k],splitTarget=(e->split_muted[k] || (speech && e->speak_pause[k])) ? 0.f:1.f;
        /* Test the unpanned output only once the tract can retire. The
         * formant path has a higher quantization floor than the chip models. */
        const float quiet_limit = chip_renderer ? 2684.f : 16938.f;
        int quiet_drain = drain >= 3;
        if (!external && !edge_low_active && !edge_clip_active && !quiet_drain && !ringActive &&
            !fade_out_eq && onset >= onset_length && !replacementTail && splitGain == splitTarget &&
            previous_mod_level == mod_level && pan0 == pan1) {
            float gain = (1.f/(65536.f*4096.f)) * renderer_gain;
            gain *= mod_level;
            gain *= e->unison_voice_gain[k] * splitGain;
            float left_pan = pan0 > 0 ? 1-pan0 : 1;
            float right_pan = pan0 < 0 ? 1+pan0 : 1;
            for (int i=0; i<CTL; ++i) {
                float sample = (chip_renderer ? chip_l[i] : (float)mono[i]) * gain;
                float l = sample * left_pan, r = sample * right_pan;
                bus_l[i] += l;
                bus_r[i] += r;
                if (i>=CTL-2) e->voice_end[k].samples[i-(CTL-2)] = (struct jv_stereo){l,r};
            }
        } else for(int i=0;i<CTL;++i) {
            float pan=pan0+(pan1-pan0)*(i+1)/CTL, gain=1.0f/(65536.0f*4096.0f);
            float sample_l=chip_renderer ? chip_l[i]:(float)mono[i];
            float sample_r=external ? (chip_renderer ? chip_r[i]:(float)mono_r[i]) : sample_l;
            if(edge_low_active || edge_clip_active){
                edge_low+=edge_low_step;edge_clip+=edge_clip_step;
                if(edge_low_active){
                    sample_l=jv_edge_soft_low(sample_l,&edge_l,edge_low);
                    if(external)sample_r=jv_edge_soft_low(sample_r,&edge_r,edge_low);
                    else {sample_r=sample_l;edge_r=edge_l;}
                }
                if(edge_clip_active){
                    sample_l=jv_edge_drive(sample_l,edge_clip,hf_clip_l);
                    sample_l=jv_edge_high_presence(sample_l,&presence_l,edge_clip);
                    if(external){sample_r=jv_edge_drive(sample_r,edge_clip,hf_clip_r);
                        sample_r=jv_edge_high_presence(sample_r,&presence_r,edge_clip);}
                    else sample_r=sample_l;
                    gain*=1+.41253754f*edge_clip; /* +3 dB at maximum. */
                }
            }
            if (quiet_drain && (fabsf(sample_l) >= quiet_limit || fabsf(sample_r) >= quiet_limit))
                quiet_drain = 0;
            gain*=renderer_gain;
            gain*=previous_mod_level+(mod_level-previous_mod_level)*(i+1)/CTL;
            if(ringActive){
                float wave;
                switch(ringWave){
                case JV_MW_TRIANGLE:wave=1-4*fabsf(phase-.5f);break;
                case JV_MW_SAW_UP:wave=2*phase-1;break;
                case JV_MW_SAW_DOWN:wave=1-2*phase;break;
                case JV_MW_SQUARE:wave=phase<.5f ? 1:-1;break;
                case JV_MW_SAMPLE_HOLD:wave=e->ring_held[k];break;
                default:wave=rs;{float next=rs*rcStep+rc*rsStep;rc=rc*rcStep-rs*rsStep;rs=next;}break;
                }
                float elapsed=ringElapsed+(float)i/FS;
                const jv_lfo_config *l=&e->modulation.lfo[2];
                float fade=elapsed<l->delay ? 0:l->fade<=0 ? 1:jv_mod_clamp((elapsed-l->delay)/l->fade,0,1);
                float ringSample=ringAmp*fade*wave;
                if(pickGlobal)globalRingWave[i]=ringSample;
                if(voiceRingActive){float depth=ringBefore+(ringDepth-ringBefore)*(i+1)/CTL;
                    gain*=1-fabsf(depth)+depth*ringSample;}
                phase+=inc;if(phase>=1){phase-=floorf(phase);if(ringWave==JV_MW_SAMPLE_HOLD)e->ring_held[k]=jv_mod_random(&e->ring_rng[k]);}
            }
            if(fade_out_eq) {
                float t=i/(float)(CTL-1);
                gain*=(1-t)*(1-t)*(1+2*t);
            }
            if(onset<onset_length){gain*=(float)onset/onset_length;++onset;}
            if(replacementTail){unsigned remaining=e->tail_frames[k];gain*=remaining ? (float)(remaining-1)/(speech ? JV_SPEAK_FADE:JV_TAIL_FRAMES):0;if(remaining)--e->tail_frames[k];}
            if(splitGain!=splitTarget){
                float step=1.f/JV_ONSET_FRAMES;
                splitGain=splitTarget>splitGain ? fminf(splitTarget,splitGain+step):fmaxf(splitTarget,splitGain-step);
            }
            gain*=e->unison_voice_gain[k]*splitGain;
            struct jv_stereo output;
            if(external && pan!=0){
                // Pan a stereo carrier rather than simply muting its far side.
                float l=sample_l,r=sample_r;
                if(pan>0){r+=(l-r)*(.5f*pan);l*=1-pan;}
                else {l+=(r-l)*(-.5f*pan);r*=1+pan;}
                output=(struct jv_stereo){l*gain,r*gain};
            }else{
                output=(struct jv_stereo){sample_l*gain*(pan>0 ? 1-pan : 1),sample_r*gain*(pan<0 ? 1+pan : 1)};
            }
            bus_l[i]+=output.l;bus_r[i]+=output.r;
            if(i>=CTL-2)e->voice_end[k].samples[i-(CTL-2)]=output;
        }
        e->voice_end[k].bus=1+(hf ? JV_BUS_HF : vt06 ? JV_BUS_VT06 : JV_BUS_DRY);
        if (hf && edge_clip_active && !edge_clip_target) {
            memset(hf_clip_l, 0, 2 * sizeof(float));
            if (hf_clip_r) memset(hf_clip_r, 0, 2 * sizeof(float));
        }
        e->edge_low_mix[k]=edge_low_target;e->edge_clip_mix[k]=edge_clip_target;
        e->edge_low_state[k][0]=edge_low_target>0 ? edge_l:0;
        e->edge_low_state[k][1]=edge_low_target>0 ? edge_r:0;
        e->edge_presence_state[k][0]=edge_clip_target>0 ? presence_l:0;
        e->edge_presence_state[k][1]=edge_clip_target>0 ? presence_r:0;
        e->ring_depth_current[k]=ringDepth;
        e->onset_frames[k]=(uint16_t)onset;
        e->split_gain[k]=splitGain;
        e->pan_current[k]=pan1;
        e->mod_level_current[k]=mod_level;
        if(e->route_count && k<=JV_MAX_VOICES){mod_squash_sum+=voice_controls[JV_CTRL_SQUASH];++mod_squash_count;}
        v->env_out=next;
        if (quiet_drain) e->drain_blocks[k]=drain_limit-1;
        int finished=!v->gate && (voiceEnvelopeFinished || !level || (speech && !next) || drain==drain_limit);
        if(finished || (replacementTail && !e->tail_frames[k]))v->active=0; /* Render the final ramp before retiring the voice. */
        if(choir_delayed)jv_choir_finish(e,k,&logical,&logical_smooth);
    }
    jv_control_values=e->controls;
    while (e->last_slot>0 && !trk[e->last_slot].voice.active) --e->last_slot;
    /* Filter each model's summed voices before Squash. Let the previous
     * model's filter ring out even after its last voice changes buses. */
    jv_mix_stolen_output(e,JV_BUS_DRY,mix_l,mix_r);
    vt06_present|=jv_mix_stolen_output(e,JV_BUS_VT06,vt06_l,vt06_r);
    hf_present|=jv_mix_stolen_output(e,JV_BUS_HF,hf_l,hf_r);
    if(vt06_present || e->vt06_eq_active){
        vt06_eq_section(&e->vt06_eq[0],vt06_eq_bell,vt06_l,CTL);
        vt06_eq_section(&e->vt06_eq[1],vt06_eq_bell,vt06_r,CTL);
        for(int i=0;i<CTL;++i){
            mix_l[i]+=vt06_l[i]*vt06_eq_trim;
            mix_r[i]+=vt06_r[i]*vt06_eq_trim;
        }
        e->vt06_eq_active=e->vt06_eq[0].z1 || e->vt06_eq[0].z2 ||
                          e->vt06_eq[1].z1 || e->vt06_eq[1].z2;
    }
    if(hf_present || e->vt06hf_eq_active){
        vt06hf_eq_stereo(e->vt06hf_eq,hf_l,hf_r,CTL);
        for(int i=0;i<CTL;++i){
            mix_l[i]+=hf_l[i]*(1.f/VT06HF_EQ_HEADROOM);
            mix_r[i]+=hf_r[i]*(1.f/VT06HF_EQ_HEADROOM);
        }
        int ringing=0;
        for(int ch=0;ch<2;++ch)for(int j=0;j<5;++j)
            ringing|=fabsf(e->vt06hf_eq[ch][j].z1)>1.e-12f || fabsf(e->vt06hf_eq[ch][j].z2)>1.e-12f;
        e->vt06hf_eq_active=hf_present || ringing;
        if(!e->vt06hf_eq_active)memset(e->vt06hf_eq,0,sizeof e->vt06hf_eq);
    }
    float squash=(float)(mod_squash_count ? mod_squash_sum/mod_squash_count:e->controls[JV_CTRL_SQUASH]);
    if(squash>0){
        float dry_l[CTL],dry_r[CTL],wet_l[CTL],wet_r[CTL];
        for(int i=0;i<CTL;++i){dry_l[i]=mix_l[i]*.7f;dry_r[i]=mix_r[i]*.7f;}
        ott_dsp_process_stereo(e->squash_left,e->squash_right,dry_l,dry_r,wet_l,wet_r,CTL);
        for(int i=0;i<CTL;++i){mix_l[i]=dry_l[i]+squash*(wet_l[i]-dry_l[i]);mix_r[i]=dry_r[i]+squash*(wet_r[i]-dry_r[i]);}
        e->squash_active=1;
    }else if(e->squash_active){ott_dsp_reset(e->squash_left);ott_dsp_reset(e->squash_right);e->squash_active=0;}
    if (target_gain==previous_gain && globalModTarget==e->global_mod_level &&
        globalRingTarget==0 && e->global_ring_depth==0 && !e->declick_remaining && !e->declick_pending) {
        float gain=target_gain*globalModTarget;
        if (squash>0) gain/=.7f;
        for (int i=0; i<CTL; ++i) {
            left[i]=mix_l[i]*gain;
            right[i]=mix_r[i]*gain;
        }
        e->last_output[0]=left[CTL-1];
        e->last_output[1]=right[CTL-1];
    } else for (int i = 0; i < CTL; ++i) {
        float gain=previous_gain+(target_gain-previous_gain)*(i+1)/CTL;
        gain*=e->global_mod_level+(globalModTarget-e->global_mod_level)*(i+1)/CTL;
        float gd=e->global_ring_depth+(globalRingTarget-e->global_ring_depth)*(i+1)/CTL;
        if(gd!=0)gain*=1-fabsf(gd)+gd*globalRingWave[i];
        if(squash>0)gain/=.7f;
        left[i]=mix_l[i]*gain;
        right[i]=mix_r[i]*gain;
        if(e->declick_pending){
            e->declick_offset[0]=e->last_output[0]-left[i];e->declick_offset[1]=e->last_output[1]-right[i];
            e->declick_remaining=JV_DECLICK_FRAMES;e->declick_pending=0;
        }
        if(e->declick_remaining){
            float phase=(JV_DECLICK_FRAMES-e->declick_remaining)/(float)JV_DECLICK_FRAMES;
            float fade=.5f+.5f*cosf(3.141592653589793f*phase);
            left[i]+=e->declick_offset[0]*fade;right[i]+=e->declick_offset[1]*fade;--e->declick_remaining;
        }
        e->last_output[0]=left[i];e->last_output[1]=right[i];
    }
    e->mix_gain=target_gain;e->global_mod_level=globalModTarget;e->global_ring_depth=globalRingTarget;
    jv_carrier=NULL;
    jv_fric_noise_gain=NULL;
    jv_grain=NULL;
    jv_divide=NULL;
}
void jv_render_input(jv_engine *e,const float *input_l,const float *input_r,float *left,float *right)
{
    jv_render_carriers(e,input_l,input_r,input_l,input_r,left,right);
}
void jv_render_stereo(jv_engine *e,float *left,float *right){jv_render_input(e,NULL,NULL,left,right);}

void jv_render(jv_engine *e, float *out) {
    float left[CTL],right[CTL];jv_render_stereo(e,left,right);
    for(int i=0;i<CTL;++i)out[i]=(left[i]+right[i])*.5f;
}
