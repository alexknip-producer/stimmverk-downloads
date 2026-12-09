/* SPDX-License-Identifier: GPL-3.0-only */
#include "../src/VoiceEngine.c"
#include <assert.h>
#include <stdio.h>

/* Snapshot the independent dry engines to test a mixed-model SPEAK overlap.
 * Squash stays disabled; its allocated objects must not be shared or freed twice. */
static jv_engine *vt06hf_bus_snapshot(const jv_engine *source)
{
    jv_engine *copy=jv_create();assert(copy);
    ott_dsp_t *left=copy->squash_left,*right=copy->squash_right;
    memcpy(copy,source,sizeof *copy);
    copy->squash_left=left;copy->squash_right=right;
    return copy;
}

/* F5 feedback captured from c18eb80. Compare the signal at the section's
 * output, including the wide feedforward gain above a quarter sample rate. */
static void fifth_formant_response(void)
{
    static const struct { unsigned ratio; float zerfall; int32_t b, c; } reference[] = {
        {4096, 1.f, 2144176341, -1070686338},
        {32768, .5f, 2025719977, -1051036523},
        {65536, .5f, 1719717296, -1028811351},
        {65536, 0.f, 82008845, -1028811351},
        {131072, .5f, 696528600, -985760986},
        {131072, 0.f, -2051094757, -985760986},
        {262144, 0.f, -1971040737, -904989241},
        {1048576, 0.f, -1525223116, -541899778},
    };
    float saved = jv_zerfall_amount;
    for (unsigned i = 0; i < NELEM(reference); ++i) {
        jv_zerfall_amount = reference[i].zerfall;
        tract_pole_cache cache = {0};
        tract_resonator actual = fifth_formant_pole(&cache, reference[i].ratio);
        tract_resonator old = {.b = reference[i].b, .c = reference[i].c};
        old.input = (1LL << 30) - old.b - old.c;
        for (int noise = 0; noise <= 1; ++noise) {
            int32_t history[2] = {0}, old_history[2] = {0}, seed = 314;
            double error = 0, energy = 0;
            for (unsigned frame = 0; frame < 4096; ++frame) {
                int input = noise ? (int)(noise32(&seed) >> 12) - 524288 : (frame == 0 ? 1 << 24 : 0);
                int32_t expected = tract_sample(old, input, old_history);
                int32_t output = tract_sample(actual, input, history);
                double delta = (double)output - expected;
                error += delta * delta;
                energy += (double)expected * expected;
            }
            assert(energy > 0 && error < 1e-5 * energy);
        }
    }
    jv_zerfall_amount = saved;
}

/* Captured at the F1 and F4 inputs on 2559ef9. One block crosses a glottal
 * wrap while voicing and frication fall and aspiration rises. */
static void voice_source_reference(void)
{
    static const struct { unsigned frame; int oral, frication; } reference[] = {
        {0, -7483, -12993}, {1, 6253, 10143}, {2, -8162, -338},
        {3, 7011, -3804}, {7, 683, -17202}, {21, -11167, 8926},
        {31, 800, 2505}, {45, 25938, 3078}, {63, -3253, -470}
    };
    jv_engine *engine = jv_create();
    assert(engine);
    jv_grain = &engine->grain[1];
    voice_settings settings = {.breath = 42, .buzz = 76};
    voice_history history = {.phase = 0xf0000000u, .jitter = 3, .source_lowpass = 500};
    sing_t speech = {.pv = 27000, .gv = 19000, .pa = 2400, .ga = 8000, .pf = 9000, .gf = 1000};
    vmod_t block = {.inc = pitch_inc(88 * 16)};
    voice_source source = prepare_voice_source(&settings, &speech, &history, &block, 76 << 8, 314);
    tract_drive samples[CTL];
    for (unsigned i = 0; i < CTL; ++i) samples[i] = voice_source_sample(&source, &block, i, 0);
    for (unsigned i = 0; i < NELEM(reference); ++i) {
        tract_drive sample = samples[reference[i].frame];
        assert(sample.oral == reference[i].oral && sample.frication == reference[i].frication);
    }
    assert(source.phase == 3637550126u && source.jitter == -6);
    assert(source.lowpass == -25 && source.noise == 1779534032);
    jv_grain = NULL;
    jv_destroy(engine);
}

/* Intermediate and audible trajectories captured from 5bd412b. Changing
 * either the phone rate or Glide must take effect on the current tick. */
static void formant_transition_reference(void)
{
    const int32_t targets[][3] = {{505, 1498, 2615}, {731, 1080, 2454}};
    static const struct {
        unsigned target, shift;
        double glide;
        unsigned ticks;
        int16_t intermediate[3], audible[3];
    } cases[] = {
        {0, 2, .5, 1, {502,1489,2599}, {504,1495,2611}},
        {1, 3, 0, 23, {556,1374,2548}, {527,1472,2588}},
        {0, 1, 0, 7, {532,1407,2553}, {533,1442,2574}},
        {1, 1, .8, 3, {713,1054,2396}, {713,1054,2396}},
        {0, 2, .5, 5, {544,1364,2514}, {609,1243,2466}},
        {1, 2, .8, 4, {713,1054,2396}, {713,1054,2396}},
        {0, 0, 0, 1, {493,1462,2553}, {493,1462,2553}},
    };
    formant_transition transition = {0};
    int16_t audible[3] = {0};
    for (unsigned i = 0; i < NELEM(cases); ++i) {
        for (unsigned tick = 0; tick < cases[i].ticks; ++tick)
            advance_formants(&transition, audible, targets[cases[i].target], cases[i].shift,
                             cases[i].glide, 13, i == 0 && tick == 0);
        assert(!memcmp(transition.intermediate, cases[i].intermediate, sizeof audible));
        assert(!memcmp(audible, cases[i].audible, sizeof audible));
    }
}

static void syllable_and_timing_reference(void)
{
    for (unsigned interval = 0; interval <= UINT16_MAX; ++interval) {
        unsigned previous = interval ? interval * 113u >> 6 : 256;
        assert(consonant_scale(interval) == (unsigned)clamp(previous, 128, 256));
    }
    const uint8_t marked[] = {SYB | PH_S, PH_N, PH_A, PH_E, SYB | PH_T, PH_S};
    uint8_t phones[SY_N];
    native_span native[SY_N];
    unsigned nucleus;
    assert(decode_syllable(marked, NULL, 6, SY_N, phones, native, &nucleus) == 4 && nucleus == 2);
    assert(decode_syllable(marked, NULL, 6, 2, phones, native, &nucleus) == 2 && nucleus == 1);
    assert(decode_syllable(marked + 4, NULL, 2, SY_N, phones, native, &nucleus) == 2 && nucleus == 1);
    assert(decode_syllable(marked, NULL, 0, SY_N, phones, native, &nucleus) == 0 && nucleus == 0);
}

static void note_syllable_carry(void)
{
    sing_t old = {.ph = {PH_A, PH_S, PH_X, PH_N, PH_T, PH_RR}, .np = 6, .cd = 1,
                  .ich_mask = 1u << 2};
    old.native[2] = (native_span){.entry = REPEAT_SSI, .count = 2, .first = 31, .durations = 9};
    note_syllable next = {.phones = {PH_X, PH_E}, .count = 2, .nucleus = 1, .ich_mask = 1};
    sing_t s = old;
    install_note_syllable(&s, &next, 1);
    const uint8_t expected[] = {PH_S, PH_X, PH_N, PH_T, PH_X, PH_E};
    assert(s.np == sizeof expected && !memcmp(s.ph, expected, sizeof expected));
    assert(s.nu == 5 && s.cd == 6 && s.fast == 4 && s.ich_mask == 0x12);
    assert(!memcmp(&s.native[1], &old.native[2], sizeof(native_span)));
    assert(!s.native[4].entry);

    s = old;
    install_note_syllable(&s, &next, 0);
    assert(s.fast == 0 && s.np == 2 && s.ich_mask == 1);
    s = old;
    s.i = s.cd;
    install_note_syllable(&s, &next, 1);
    assert(s.fast == 0 && s.np == 2);
    s = old;
    next.count = 1;
    next.nucleus = 0;
    install_note_syllable(&s, &next, 1);
    assert(s.jv_consonant_unit && s.fast == 0 && s.np == 1 && s.ph[0] == PH_X);
}

static void repeated_dash_holds_coda(void)
{
    jv_engine *e = jv_create();
    assert(e);
    jv_text(e, "last - - ask", LG_EN);
    int pitch = 60, id = 1;
    jv_note_on(e, 0, pitch, 100, 0, id);
    float l[CTL], r[CTL];
    for (int block = 0; block < 120; ++block) jv_render_stereo(e, l, r);
    sing_t original = sing[1];
    assert(original.cd < original.np);
    for (int note = 2; note <= 4; ++note) {
        assert(jv_legato_note(e, 0, &pitch, &id, 0, 60 + note, note, 100, 0));
        pitch = 60 + note;
        id = note;
        jv_render_stereo(e, l, r);
        const sing_t *s = &sing[1];
        if (note < 4) {
            assert(s->mel && s->i == original.nu && !s->tb && !s->cdon);
            assert(s->np == original.np && s->cd == original.cd);
            assert(!memcmp(s->ph, original.ph, s->np));
        } else {
            assert(!s->mel && s->fast == original.np - original.cd);
            assert(!memcmp(s->ph, original.ph + original.cd, s->fast));
        }
    }
    jv_destroy(e);
}

/* Note-off in the onset keeps the nucleus for its release interval.
 * Note-off during a held nucleus opens the coda on the same control tick. */
static void phoneme_clock_release(void)
{
    sing_t early = {.ph = {PH_S, PH_A, PH_N}, .np = 3, .nu = 1, .cd = 2, .tb = 2};
    phoneme_clock_gate(&early, 1);
    phoneme_clock_gate(&early, 0);
    phoneme_clock_tick(&early, LG_EN);
    assert(early.cdon && early.i == 0 && early.tb == 1);
    phoneme_clock_tick(&early, LG_EN);
    assert(early.i == 1 && early.tb == sy_ms(70));
    for (unsigned i = 0; i < sy_ms(70); ++i) phoneme_clock_tick(&early, LG_EN);
    assert(early.i == 2 && early.tb > 0);

    sing_t held = {.ph = {PH_A, PH_N}, .np = 2, .cd = 1};
    phoneme_clock_gate(&held, 1);
    phoneme_clock_enter(&held, LG_EN);
    phoneme_clock_tick(&held, LG_EN);
    assert(held.i == 0 && held.tb == 0 && !held.cdon);
    phoneme_clock_gate(&held, 0);
    phoneme_clock_tick(&held, LG_EN);
    assert(held.cdon && held.i == 1 && held.tb > 0);
    unsigned remaining = held.tb;
    phoneme_clock_gate(&held, 0);
    assert(held.tb == remaining);

    sing_t open = {.ph = {PH_A}, .np = 1, .cd = 1, .gated = 1};
    phoneme_clock_gate(&open, 0);
    phoneme_clock_tick(&open, LG_EN);
    assert(open.cdon && open.i == 0 && open.tb == 0);
}

static void formant_tuning_reference(void)
{
    /* Hash each Q16 tuning ratio as an integer, independent of byte order. */
    uint32_t hash = 2166136261u;
    for (int pitch = -768; pitch <= 767; ++pitch) hash = (hash ^ fmt_ratio(pitch)) * 16777619u;
    assert(hash == 0x898c07e7u);
    assert(fmt_ratio(INT32_MIN) == fmt_ratio(-768) && fmt_ratio(INT32_MAX) == fmt_ratio(767));
}

/* The zero ramp must leave the tract ringing and the source ready for the
 * next driven block, including noise, jitter, PWM, Grain and Divide. */
static void undriven_formant_history(void)
{
    float zero[CTL] = {0};
    enum { blocks = 5 };
    int32_t audio[2][blocks][CTL] = {0};
    jv_engine *engine[2];
    for (int pass = 0; pass < 2; ++pass) {
        jv_engine *e = engine[pass] = jv_create();
        assert(e);
        jv_seed(e, 314);
        jv_text(e, "a", LG_EN);
        jv_note_on(e, 0, 79, 103, 0, 1);
        float left[CTL], right[CTL];
        for (int i = 0; i < 24; ++i) jv_render_stereo(e, left, right);
        voice_slot *t = &e->tracks[1];
        assert(t->voice.active);
        t->settings.buzz = 64;
        jv_control(e, JV_CTRL_GRAIN, .8);
        jv_control(e, JV_CTRL_CARRIER, .6);
        jv_grain = &e->grain[1];
        jv_divide = &e->divide[1];
        jv_carrier_shape = &e->carrier_shape[1];
        jv_pwm_smooth = &e->pwm_smooth[1];
        jv_divide_levels intervals = jv_divide_targets(.9f);
        vmod_t m = {.inc = pitch_inc(79*16), .pitch16 = 79*16,
                    .amp0 = 24000, .amp1 = 24000, .shape = 64 << 8, .divide = &intervals};
        for (int b = 0; b < blocks; ++b) {
            m.release_drive = b == blocks-1 ? NULL : (pass ? silent_release_drive : zero);
            jv_grain_prepare(jv_grain, .8f);
            formant_word_render(t, &t->voice, audio[pass][b], CTL, &m, &e->noise, e->formant_wet[1]);
        }
    }
    assert(memcmp(audio[0], audio[1], sizeof audio[0]) == 0);
    int32_t silence[CTL] = {0};
    assert(memcmp(audio[0][0], silence, sizeof silence) != 0);
    assert(memcmp(audio[0][blocks-1], silence, sizeof silence) != 0);
    jv_engine *a = engine[0], *b = engine[1];
    assert(a->noise == b->noise);
    assert(!memcmp(&a->tracks[1].voice.history, &b->tracks[1].voice.history, sizeof(voice_history)));
    assert(!memcmp(&a->grain[1], &b->grain[1], sizeof(jv_grain_state)));
    assert(!memcmp(&a->divide[1], &b->divide[1], sizeof(jv_divide_state)));
    assert(a->carrier_shape[1] == b->carrier_shape[1] && a->pwm_smooth[1] == b->pwm_smooth[1]);
    jv_grain = NULL;
    jv_divide = NULL;
    jv_carrier_shape = jv_pwm_smooth = NULL;
    jv_destroy(a);
    jv_destroy(b);
}

/* Reusing a reserve slot must invalidate its old chip histories, including
 * the right channel left over from an earlier stereo external carrier. */
static void reserve_chip_histories(void)
{
    jv_engine *e = jv_create();
    assert(e);
    const int source = 1, dest = JV_MAX_VOICES + 1;
    for (int live = 0; live < 2; ++live) {
        int cold = 1 - live;
        e->votrax[source][cold].profile = 0;
        e->sv02[source][cold].initialized = 0;
        e->votrax[dest][cold].profile = JV_VTRX_SV01;
        e->sv02[dest][cold].initialized = 1;
        e->votrax[source][live].profile = JV_VTRX_VT06HF;
        e->votrax[source][live].vs6.hf_clip_residual[0] = .375f;
        e->sv02[source][live].initialized = 1;
        e->sv02[source][live].burst_level = .625f;
        jv_move_voice(e, dest, source);
        assert(!e->votrax[dest][cold].profile && !e->sv02[dest][cold].initialized);
        assert(e->votrax[dest][live].profile == JV_VTRX_VT06HF);
        assert(e->votrax[dest][live].vs6.hf_clip_residual[0] == .375f);
        assert(e->sv02[dest][live].initialized && e->sv02[dest][live].burst_level == .625f);
    }
    jv_destroy(e);
}

/* A second key in the same chord must not steal a sounding release for an
 * unrendered layer. A later key can steal real audio from that same reserve. */
static void unison_steals_from_full_reserve(void)
{
    jv_engine *e=jv_create();assert(e);
    float left[CTL],right[CTL];
    for(int model=0;model<JV_VTRX_COUNT;++model){
        jv_reset(e);
        jv_text(e,"aaaa aaaa aaaa",LG_DE);
        jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(model));
        jv_control(e,JV_CTRL_UNISON,1);
        jv_control(e,JV_CTRL_UNISON2,1);
        jv_control(e,JV_CTRL_UNISON3,1);
        jv_control(e,JV_CTRL_VOICES,1);
        jv_control(e,JV_CTRL_IMAGE,.8);
        jv_control(e,JV_CTRL_RELEASE,.75);
        jv_note_on(e,0,48,100,0,1);
        for(int b=0;b<80;++b)jv_render_stereo(e,left,right);
        jv_note_off(e,0,48,1);
        jv_note_on(e,0,52,100,0,2);
        jv_note_on(e,0,55,100,1,3);
        for(int k=JV_MAX_VOICES+1;k<NTRK;++k)assert(trk[k].voice.active && e->ids[k]==1);
        for(int bus=0;bus<JV_BUS_COUNT;++bus)assert(!e->steal_fades[bus].blocks);

        for(int b=0;b<12;++b)jv_render_stereo(e,left,right);
        jv_note_on(e,0,59,100,1,4);
        int bus=model==JV_VTRX_VT06HF ? JV_BUS_HF : model==JV_VTRX_VT06 ? JV_BUS_VT06 : JV_BUS_DRY;
        const struct jv_steal_fade *fade=&e->steal_fades[bus];
        if (!jv_voice_available(model)) {
            assert(!fade->level[0].l && !fade->level[0].r);
            continue;
        }
        assert(fade->level[0].l || fade->level[0].r);
        for(int b=0;b<JV_STEAL_BLOCKS;++b){
            for(int i=0;i<JV_BUS_COUNT;++i)assert(e->steal_fades[i].blocks==(i==bus ? JV_STEAL_BLOCKS-b : 0));
            jv_render_stereo(e,left,right);
            for(int i=0;i<CTL;++i)assert(isfinite(left[i]) && isfinite(right[i]));
        }
        assert(!fade->blocks);
    }
    jv_destroy(e);
}

static void vt06hf_bus_lifecycle(void)
{
    jv_engine *mixed=jv_create();assert(mixed);
    jv_control(mixed,JV_CTRL_VTRX,jv_vtrx_normalized(JV_VTRX_VT06HF));
    assert(jv_speak_start(mixed,"aaaa",LG_EN,NULL,NULL,1,0,55,100,1));
    float out[3][2][CTL];
    for(int b=0;b<80;++b)jv_render_stereo(mixed,out[0][0],out[0][1]);
    assert(mixed->vt06hf_eq_active);
    /* Replacing a phrase creates a tail. Switching the new phrase's model
     * leaves that tail as HF, even though the global selector is now SV01. */
    assert(jv_speak_start(mixed,"aaaa",LG_EN,NULL,NULL,1,0,60,100,2));
    jv_control(mixed,JV_CTRL_VTRX,jv_vtrx_normalized(JV_VTRX_SV01));
    mixed->declick_pending=mixed->declick_remaining=0;
    jv_engine *hf=vt06hf_bus_snapshot(mixed),*other=vt06hf_bus_snapshot(mixed);
    int hf_voices=0,other_voices=0;
    for(int k=1;k<NTRK;++k){
        int is_hf=mixed->speak_voice[k]==1+JV_VTRX_VT06HF;
        if(mixed->tracks[k].voice.active){hf_voices+=is_hf;other_voices+=!is_hf;}
        if(is_hf)other->tracks[k].voice.active=0;
        else hf->tracks[k].voice.active=0;
    }
    assert(hf_voices && other_voices);
    memset(other->vt06hf_eq,0,sizeof other->vt06hf_eq);other->vt06hf_eq_active=0;
    double hf_energy=0,other_energy=0,orphan_tail=0;
    for(int b=0;b<400;++b){
        jv_render_stereo(mixed,out[0][0],out[0][1]);
        jv_render_stereo(hf,out[1][0],out[1][1]);
        jv_render_stereo(other,out[2][0],out[2][1]);
        assert(!other->vt06hf_eq_active);
        for(int ch=0;ch<2;++ch)for(int i=0;i<CTL;++i){
            assert(fabsf(out[0][ch][i]-out[1][ch][i]-out[2][ch][i])<2.e-6f);
            hf_energy+=(double)out[1][ch][i]*out[1][ch][i];
            other_energy+=(double)out[2][ch][i]*out[2][ch][i];
            if(b>10)orphan_tail+=(double)out[1][ch][i]*out[1][ch][i];
        }
    }
    assert(hf_energy>1.e-6 && orphan_tail>1.e-12);
    if (jv_voice_available(JV_VTRX_SV01)) assert(other_energy>1.e-6);
    else assert(other_energy==0);
    assert(!hf->vt06hf_eq_active && !mixed->vt06hf_eq_active);
    /* Panic and reset must clear a ringing bus, not just the voice slots. */
    for(int reset=0;reset<2;++reset){
        jv_control(hf,JV_CTRL_VTRX,jv_vtrx_normalized(JV_VTRX_VT06HF));
        jv_text(hf,"aaaa",LG_EN);jv_note_on(hf,0,60,100,0,3);
        for(int b=0;b<30;++b)jv_render_stereo(hf,out[1][0],out[1][1]);
        assert(hf->vt06hf_eq_active);
        if(reset)jv_reset(hf);else jv_panic(hf);
        for(int b=0;b<100;++b){
            jv_render_stereo(hf,out[1][0],out[1][1]);
            assert(!hf->vt06hf_eq_active);
            for(int i=0;i<CTL;++i)assert(out[1][0][i]==0 && out[1][1][i]==0);
        }
    }
    jv_destroy(mixed);jv_destroy(hf);jv_destroy(other);
}

static void held_vowel(jv_engine *e,const char *word,int *f) {
    jv_reset(e);jv_text(e,word,LG_RU);jv_note_on(e,0,60,100,0,1);
    float out[JV_BLOCK];for(int k=0;k<200;++k)jv_render(e,out);
    const sing_t *s=sing_view(&trk[1]);assert(s->live && ph_vowel(sing_phon(s)));
    for(int j=0;j<3;++j)f[j]=s->f[j];
}
static void bare_sound(jv_engine *e,int lang,const char *word,int burst) {
    jv_reset(e);jv_control(e,JV_CTRL_BUZZ,1);jv_control(e,JV_CTRL_BREATH,0);jv_text(e,word,lang);jv_note_on(e,0,60,100,0,1);
    float out[JV_BLOCK];double early=0,late=0;
    for(int k=0;k<500;++k){jv_render(e,out);for(int j=0;j<JV_BLOCK;++j){assert(isfinite(out[j]));if(k<100)early+=out[j]*out[j];if(k>=400)late+=out[j]*out[j];}}
    if(!(early>1e-7 && (burst ? late<early*.02:late>1e-7)))fprintf(stderr,"bare %s lang%d: early%g late%g\n",word,lang,early,late);
    assert(early>1e-7);assert(burst ? late<early*.02:late>1e-7);
}
static void unison_toggle_continuity(int initially_on,int external,int squash) {
    jv_engine *changed=jv_create(),*reference=jv_create();assert(changed && reference);
    for(int side=0;side<2;++side){jv_engine *e=side ? reference:changed;
        jv_seed(e,1234);jv_reset(e);jv_control(e,JV_CTRL_UNISON,initially_on);jv_control(e,JV_CTRL_VOICES,31.0/63);
        jv_control(e,JV_CTRL_EXT_INPUT,external);jv_control(e,JV_CTRL_SQUASH,squash ? .6:0);jv_text(e,"aaaa",LG_EN);
        jv_note_on(e,0,60,100,0,1);}
    float in[JV_BLOCK],al[JV_BLOCK],ar[JV_BLOCK],bl[JV_BLOCK],br[JV_BLOCK];double energy=0;
    for(int block=0;block<120;++block){
        if(block==60)jv_control(changed,JV_CTRL_UNISON,!initially_on);
        if(block==90){jv_note_off(changed,0,60,1);jv_note_off(reference,0,60,1);}
        for(int i=0;i<JV_BLOCK;++i)in[i]=(float)(.12*sin(6.283185307179586*220*(block*JV_BLOCK+i)/JV_SAMPLE_RATE));
        jv_render_input(changed,external ? in:NULL,external ? in:NULL,al,ar);
        jv_render_input(reference,external ? in:NULL,external ? in:NULL,bl,br);
        for(int i=0;i<JV_BLOCK;++i){assert(fabsf(al[i]-bl[i])<1e-6f && fabsf(ar[i]-br[i])<1e-6f);energy+=fabsf(al[i]);}
    }
    assert(energy>.001);jv_destroy(changed);jv_destroy(reference);
}

/* At full Breath a tone sent only to the left input must disappear,
 * leaving the same non-silent aspiration in both channels. */
static void vtrx_external_breath(void)
{
    float tone[JV_BLOCK], silence[JV_BLOCK] = {0}, left[JV_BLOCK], right[JV_BLOCK];
    for (int mode = 1; mode < JV_VTRX_COUNT; ++mode) {
        if (!jv_voice_available(mode)) continue;
        for (int breath = 0; breath <= 1; ++breath) {
            jv_engine *e = jv_create();
            assert(e);
            jv_control(e, JV_CTRL_VTRX, jv_vtrx_normalized(mode));
            jv_control(e, JV_CTRL_EXT_INPUT, 1);
            jv_control(e, JV_CTRL_BREATH, breath);
            jv_text(e, "aa", LG_EN);
            jv_note_on(e, 0, 48, 100, 0, 1);
            double energy = 0;
            for (int b = 0; b < 100; ++b) {
                for (int i = 0; i < JV_BLOCK; ++i)
                    tone[i] = (float)sin(6.28318530718 * 440 * (b * JV_BLOCK + i) / JV_SAMPLE_RATE);
                jv_render_input(e, tone, silence, left, right);
                for (int i = 0; i < JV_BLOCK; ++i) {
                    assert(breath ? left[i] == right[i] : right[i] == 0);
                    energy += left[i] * left[i];
                }
            }
            assert(energy > .001);
            jv_destroy(e);
        }
    }
}

/* With zero Release a pulse already in the tract keeps ringing. Switching
 * the stereo carrier after drive has reached zero must not change that tail. */
static void tract_ringout(int profile)
{
    jv_engine *voices[2]={jv_create(),jv_create()};
    for(int k=0;k<2;++k) {
        jv_engine *e=voices[k];assert(e);
        jv_seed(e,23);jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(profile));
        jv_control(e,JV_CTRL_EXT_INPUT,1);jv_control(e,JV_CTRL_RELEASE,0);
        jv_control(e,JV_CTRL_BREATH,0);jv_text(e,"a",LG_DE);jv_note_on(e,0,55,110,0,1);
    }
    double tail[2]={0};
    for(int b=0;b<320;++b) {
        float out[2][2][CTL];
        for(int k=0;k<2;++k) {
            float left[CTL],right[CTL];
            for (int i=0;i<CTL;++i) {
                int n=b*CTL+i;
                left[i]=.25f*sinf(2*3.14159265f*440*n/FS);
                right[i]=.25f*cosf(2*3.14159265f*660*n/FS);
                if (k && b>=102) left[i]=right[i]=0;
            }
            if (b==100) jv_note_off(voices[k],0,55,1);
            jv_render_input(voices[k],left,right,out[k][0],out[k][1]);
        }
        for(int ch=0;ch<2;++ch) for(int i=0;i<CTL;++i) {
            assert(out[0][ch][i]==out[1][ch][i]);
            if(b>=102 && b<115) tail[ch]+=(double)out[0][ch][i]*out[0][ch][i];
        }
    }
    assert(tail[0]>1e-9 && tail[1]>1e-9);
    for(int k=0;k<2;++k) { assert(!jv_active(voices[k]));jv_destroy(voices[k]); }
}

/* T is still closed at early key-up. Its release strobe must run before
 * the main envelope begins to consume the level captured at note-off. */
static void manual_stop_release(void)
{
    jv_engine *e=jv_create();assert(e);
    jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(JV_VTRX_SV02));
    jv_control(e,JV_CTRL_RELEASE,0);jv_text(e,"t",LG_DE);jv_note_on(e,0,50,105,0,1);
    float audio[CTL];
    for (int b=0;b<3;++b) jv_render(e,audio);
    int level=e->envelope[1],burst=0;
    jv_note_off(e,0,50,1);
    for (int b=0;b<300;++b) {
        jv_render(e,audio);
        const sing_t *s=sing_view(&trk[1]);
        if (sing_phon(s)==PH_T && s->st && s->tb) {
            assert(e->envelope[1]==level);
            for (int i=0;i<CTL;++i) if(fabsf(audio[i])>.0001f) burst=1;
        }
    }
    assert(burst && !jv_active(e));
    jv_destroy(e);
}

static void sv02_zwei_onset(void)
{
    jv_engine *e = jv_create();
    assert(e);
    jv_control(e, JV_CTRL_VTRX, jv_vtrx_normalized(JV_VTRX_SV02));
    jv_text(e, "zwei", LG_DE);
    jv_note_on(e, 0, 39, 105, 0, 1);
    float audio[CTL];
    int saw_s = 0, saw_v = 0;
    for (int b = 0; b < 250; ++b) {
        jv_render(e, audio);
        const sc02_voice *chip = &e->sv02[1][0];
        if (chip->command.code == SC02_S) saw_s = 1;
        if (chip->command.code == SC02_V) {
            assert(saw_s && chip->coloured_noise_code == SC02_S && chip->voice_phase == 0);
            saw_v = 1;
        }
    }
    assert(saw_v);
    jv_destroy(e);
}

static void sv02_camera_vowels(void)
{
    jv_engine *e = jv_create();
    assert(e);
    jv_text(e, "Camera - map", LG_EN);
    jv_control(e, JV_CTRL_VTRX, jv_vtrx_normalized(JV_VTRX_SV02));
    const uint8_t expected[] = {SC02_AE, SC02_ER, SC02_UH3, SC02_UH3, SC02_AE};
    float audio[CTL];
    for (unsigned note = 0; note < sizeof expected; ++note) {
        int id = (int)note + 1;
        jv_note_on(e, 0, 41, 105, 0, id);
        int slot = 1;
        while (slot <= JV_MAX_VOICES && !e->key_down[slot]) ++slot;
        assert(slot <= JV_MAX_VOICES);
        jv_render(e, audio);
        if (note == 1 || note == 2) {
            const sc02_voice *v = &e->sv02[slot][0];
            assert(v->command.code == (note == 1 ? SC02_M : SC02_R));
            assert(!v->voice_phase && v->field[SC02_VA].value);
        }
        for (unsigned b = 1; b < 200; ++b) jv_render(e, audio);
        assert(e->sv02[slot][0].command.code == expected[note]);
        jv_note_off(e, 0, 41, id);
    }
    jv_destroy(e);
}

static void manual_rhotic_onset(void)
{
    const char *words[]={"radio","rot","ris"};
    const unsigned phones[]={PH_RT,PH_RR,PH_RU_R};
    for (int profile=JV_VTRX_VT06;profile<JV_VTRX_COUNT;++profile) {
        if (!jv_voice_available(profile)) continue;
        for (unsigned w=0;w<3;++w) {
            jv_engine *e=jv_create();assert(e);
            unsigned lang=w ? LG_RU : LG_DE;
            jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(profile));
            jv_control(e,JV_CTRL_SHIFT,.5);jv_control(e,JV_CTRL_FORMANT_TRACK,0);
            jv_text(e,words[w],lang);jv_note_on(e,0,48,100,0,1);
            float audio[CTL];jv_render(e,audio);
            assert(sing_phon(sing_view(&trk[1]))==phones[w]);
            const phon_t *r=jv_phon(lang,phones[w]);
            if (profile==JV_VTRX_SV01) {
                const sc01_chip *c=&e->votrax[1][0].sc01.chip;
                assert(c->latched.va && c->tract_f2==sc01_nearest(vtrx_f2,r->f2));
            } else if (profile==JV_VTRX_SV02) {
                const sc02_voice *v=&e->sv02[1][0];
                assert(!v->voice_phase && v->field[SC02_F2].target==sc02_formant_code(1,r->f2));
            } else {
                const float *hz=e->votrax[1][0].vs6.destination;
                assert(fabsf(hz[1]-r->f2)<=56 && fabsf(hz[2]-r->f3)<=34);
            }
            jv_destroy(e);
        }
    }
}

/* A diffuse F retains low-frequency noise on both sides of the vowel in fünf.
 * A 20-sample average has its first null at 2.2 kHz, in the hiss band. */
static void vt06_fuenf_frication(int profile)
{
    jv_engine *e = jv_create();
    assert(e);
    jv_seed(e, 23);
    jv_control(e, JV_CTRL_VTRX, jv_vtrx_normalized(profile));
    jv_control(e, JV_CTRL_BREATH, 1);
    jv_control(e, JV_CTRL_SHIFT, .5);
    jv_control(e, JV_CTRL_FORMANT_TRACK, 0);
    jv_text(e, "fuenf", LG_DE);
    jv_note_on(e, 0, 55, 105, 0, 1);
    double low[2] = {0}, total[2] = {0};
    int blocks[2] = {0};
    for (int b = 0; b < 500; ++b) {
        if (b == 250) jv_note_off(e, 0, 55, 1);
        float out[JV_BLOCK];
        jv_render(e, out);
        if (sing_phon(&sing[1]) != PH_F) continue;
        int coda = sing[1].i != 0;
        if (++blocks[coda] <= 8) continue; /* let the preceding phone decay */
        for (int i = 0; i + 20 <= JV_BLOCK; i += 20) {
            double sum = 0;
            for (int j = i; j < i + 20; ++j) {
                sum += out[j];
                total[coda] += (double)out[j] * out[j];
            }
            low[coda] += sum * sum / 20;
        }
    }
    for (int coda = 0; coda <= 1; ++coda)
        assert(total[coda] > 0 && low[coda] > .03 * total[coda]);
    jv_destroy(e);
}

static jv_engine *vt06_noise_note(int profile, int lang, const char *word, double rate)
{
    jv_engine *e = jv_create();
    assert(e);
    jv_control(e, JV_CTRL_VTRX, jv_vtrx_normalized(profile));
    jv_control(e, JV_CTRL_BREATH, 1);
    jv_control(e, JV_CTRL_SHIFT, 13.0 / 24);
    jv_control(e, JV_CTRL_FORMANT_TRACK, 0);
    jv_control(e, JV_CTRL_SPEECH_RATE, rate);
    jv_control(e, JV_CTRL_ARTIC, 1);
    jv_text(e, word, lang);
    jv_note_on(e, 0, 55, 105, 0, 1);
    return e;
}

/* Equal-gain, 160 Hz wide probes at the two noise peaks in meinedam.wav.
 * The old F and SCH both peaked near 2.5 kHz and fail this separation. */
static void vt06_f_sch_bands(int profile)
{
    const char *words[] = {"f", "sch"};
    for (unsigned w = 0; w < NELEM(words); ++w) {
        jv_engine *e = vt06_noise_note(profile, LG_DE, words[w], 32.0 / 127);
        jv_control(e, JV_CTRL_SHIFT, .5);
        jv_control(e, JV_CTRL_RESONANCE, 72.0 / 127);
        vtrx_pole band[] = {vtrx_resonator(2300,160), vtrx_resonator(2700,160)};
        vtrx_history history[2] = {0};
        double power[2] = {0};
        for (unsigned k = 0; k < NELEM(band); ++k)
            band[k].a = .5f * (1 + band[k].c); /* peak-normalised band-pass numerator */
        for (int b = 0; b < 320; ++b) {
            float out[JV_BLOCK];
            jv_render(e,out);
            for (unsigned k = 0; k < NELEM(band); ++k)
                for (int i = 0; i < JV_BLOCK; ++i) {
                    float delayed = history[k].y2;
                    float sample = vtrx_filter(&history[k],band[k],out[i]) - delayed;
                    if (b >= 64) power[k] += (double)sample * sample;
                }
        }
        assert(power[w] > 2 * power[1-w]);
        jv_destroy(e);
    }
}

static void vt06_held_diphthongs(int profile)
{
    const struct { const char *word; unsigned vowel; int low, high, min_ms, max_ms; } cases[] = {
        {"meine", PH_IH, 1280, 1815, 10, 35}, {"heute", PH_UJ, 950, 1580, 160, 235}
    };
    for (unsigned i = 0; i < NELEM(cases); ++i) {
        jv_engine *e = vt06_noise_note(profile, LG_DE, cases[i].word, 32.0 / 127);
        jv_control(e, JV_CTRL_SHIFT, .5);
        int low = -1, high = -1;
        for (int b = 0; b < 550; ++b) {
            float out[JV_BLOCK];
            jv_render(e,out);
            if (sing_phon(&sing[1]) != cases[i].vowel) continue;
            float f2 = e->votrax[1][0].vs6.hz[1];
            if (low < 0 && f2 >= cases[i].low) low = b;
            if (high < 0 && f2 >= cases[i].high) high = b;
        }
        assert(sing_phon(&sing[1]) == cases[i].vowel && low >= 0);
        assert(high-low >= (int)sy_ms(cases[i].min_ms) && high-low <= (int)sy_ms(cases[i].max_ms));
        jv_destroy(e);
    }
}

/* Vier must reach the central vowel on one held key, even without key-up. */
static void vt06_held_vier(int profile)
{
    jv_engine *e = vt06_noise_note(profile, LG_DE, "vier", 32.0 / 127);
    jv_control(e, JV_CTRL_SHIFT, .5);
    unsigned i_blocks = 0, settled_blocks = 0;
    for (unsigned b = 0; b < 400; ++b) {
        float out[JV_BLOCK];
        jv_render(e, out);
        int phone = sing_phon(&sing[1]);
        const float f2 = e->votrax[1][0].vs6.hz[1];
        if (phone == PH_I) ++i_blocks;
        if (phone == PH_AX && f2 > 1380 && f2 < 1520) ++settled_blocks;
    }
    assert(i_blocks >= sy_ms(150) && i_blocks <= sy_ms(200));
    assert(sing_phon(&sing[1]) == PH_AX && settled_blocks >= sy_ms(180));
    jv_destroy(e);
}

/* The reference has about 470 ms of F followed by 150 ms of T closure.
 * Keep their proportion as Speech Rate changes, including the T release. */
static void vt06_kraft_coda(int profile)
{
    const double rates[] = {32.0/127, 80.0/127};
    for (unsigned i = 0; i < NELEM(rates); ++i) {
        jv_engine *e = vt06_noise_note(profile, LG_DE, "kraftwerk", rates[i]);
        int frication = 0, closure = 0, release = 0;
        for (int b = 0; b < 820; ++b) {
            if (b == 270) jv_note_off(e, 0, 55, 1);
            float out[JV_BLOCK];
            jv_render(e,out);
            if (b < 270 || !trk[1].voice.active) continue;
            unsigned phone = sing_phon(&sing[1]);
            if (phone == PH_F) ++frication;
            if (phone == PH_T && sing[1].st == 0) ++closure;
            if (phone == PH_T && sing[1].st == 1) ++release;
        }
        assert(closure && release && frication > 2.5 * closure && frication < 3.7 * closure);
        jv_destroy(e);
    }
}

/* The same T must discharge during a long English aspiration and over the
 * vowel after a short German one. Stretching the burst must not retrigger it. */
static void vt06_t_release(int profile, int lang, double rate)
{
    jv_engine *e = vt06_noise_note(profile, lang, lang == LG_EN ? "tea" : "tee", rate);
    int release = -1, vowel = -1;
    float early = 0, late = 0, burst_hz = 0, vowel_hz = 0;
    for (int b = 0; b < 600; ++b) {
        float audio[JV_BLOCK];
        jv_render(e, audio);
        if (release < 0 && sing_phon(&sing[1]) == PH_T && sing[1].st == 1) release = b;
        if (release < 0) continue;
        const vtrx_vs6_voice *tract = &e->votrax[1][0].vs6;
        if (b - release == (int)sy_ms(12)) {
            early = tract->noise_gain;
            burst_hz = tract->destination[5];
        }
        if (b - release == (int)sy_ms(70)) late = tract->noise_gain;
        if (vowel < 0 && ph_vowel(sing_phon(&sing[1]))) vowel = b;
        if (vowel >= 0 && b - vowel == (int)sy_ms(120)) {
            vowel_hz = tract->hz[5];
            break;
        }
    }
    assert(early > 0 && late < early * .1f);
    assert(vowel_hz > 0 && vowel_hz < .85f * burst_hz);
    jv_destroy(e);
}

/* The same carried T can close the previous word or join two syllables of
 * one word. The next vowel alone does not distinguish those boundaries. */
static void vt06_t_word_boundary(void)
{
    sing_t s={0};
    s.np=3; s.nu=2; s.fast=2; s.i=1;
    s.lex_syllable_count=2;
    assert(!vs6_nonfinal_t(&s,PH_T)); /* X T | vowel, new word */
    s.lex_syllable_index=1;
    assert(vs6_nonfinal_t(&s,PH_T));  /* carried into the same word */
    s.fast=0; s.i=2;
    assert(!vs6_nonfinal_t(&s,PH_T)); /* last phone of last syllable */
    s.lex_syllable_index=0;
    assert(vs6_nonfinal_t(&s,PH_T));  /* last phone before another syllable */
    s.native[s.i].entry=REPEAT_VS6;
    assert(!vs6_nonfinal_t(&s,PH_T));
}

static void vt06_compact_t(int profile,const char *word,int preceding_syllables)
{
    jv_engine *e=vt06_noise_note(profile,LG_DE,word,32.0/127);
    unsigned closure=0, vowel=0;
    float burst=0, tail=0, audio[JV_BLOCK];
    for(int n=0;n<preceding_syllables;++n){
        for(int b=0;b<100;++b)jv_render(e,audio);
        jv_note_off(e,0,55,n+1);
        for(int b=0;b<600 && jv_active(e);++b)jv_render(e,audio);
        assert(!jv_active(e));
        jv_note_on(e,0,55,105,0,n+2);
    }
    for(int b=0;b<250;++b){
        jv_render(e,audio);
        int phone=sing_phon(&sing[1]);
        float noise=e->votrax[1][0].vs6.t_release;
        if(phone==PH_T){
            if(!sing[1].st)++closure;
            else burst=fmaxf(burst,noise);
        }
        if(phone==PH_E && ++vowel==sy_ms(30)){tail=noise;break;}
    }
    assert(closure>=sy_ms(20) && closure<=sy_ms(35));
    assert(burst>0 && vowel==sy_ms(30) && tail<.1f*burst);
    jv_destroy(e);
}

/* Measure only the middle of A -> IH. The note-off still starts the offglide. */
static int vt06_offglide_blocks(int profile, const char *word)
{
    jv_engine *e = vt06_noise_note(profile, LG_DE, word, 51.0 / 127);
    int low = -1, high = -1;
    for (int b = 0; b < 420; ++b) {
        if (b == 260) jv_note_off(e, 0, 55, 1);
        float audio[JV_BLOCK];
        jv_render(e, audio);
        if (sing_phon(&sing[1]) != PH_IH) continue;
        assert(b >= 260);
        float f2 = e->votrax[1][0].vs6.hz[1];
        if (low < 0 && f2 >= 1400) low = b;
        if (f2 >= 1850) { high = b; break; }
    }
    assert(low >= 0 && high > low);
    jv_destroy(e);
    return high - low;
}

/* Use equal-length windows for the pickup and filter-clock measurements. */
enum { BLEED_WINDOW = 4410 };

enum bleed_source { INTERNAL_CARRIER, SILENT_INPUT, BREATH_ONLY };

static void held_bleed(int profile, int wire, int tick, double host_rate, int shift, int tracked_note,
                       enum bleed_source source, float *window)
{
    jv_engine *e = jv_create();
    assert(e);
    jv_seed(e, 23);
    jv_output_rate(e, host_rate);
    jv_reset(e);
    jv_control(e, JV_CTRL_VTRX, jv_vtrx_normalized(profile));
    jv_control(e, JV_CTRL_SHIFT, (shift + 12.) / 24.);
    jv_control(e, JV_CTRL_FORMANT_TRACK, tracked_note ? 1 : 0);
    jv_control(e, JV_CTRL_EXT_INPUT, source != INTERNAL_CARRIER);
    if (source != INTERNAL_CARRIER) jv_control(e, JV_CTRL_BREATH, source == BREATH_ONLY ? 1 : 0);
    jv_text(e, "ah", LG_EN);
    jv_note_on(e, 0, tracked_note ? tracked_note : 48, 105, 0, 1);
    float block[CTL];
    for (int b = 0; b < 80; ++b) jv_render(e, block);
    jv_control(e, JV_CTRL_WIRE, wire);
    jv_control(e, JV_CTRL_TICK, tick);
    for (int b = 0; b < 120; ++b) jv_render(e, block);
    for (int n = 0; n < BLEED_WINDOW; n += CTL) {
        jv_render(e, block);
        int count = BLEED_WINDOW - n < CTL ? BLEED_WINDOW - n : CTL;
        memcpy(window + n, block, count * sizeof(float));
    }
    jv_destroy(e);
}

typedef struct { double power, fraction; } bleed_measurement;

static bleed_measurement measure_bleed(const float *clean, const float *wet, double hz)
{
    double re = 0, im = 0, energy = 0, dry = 0;
    for (int i = 0; i < BLEED_WINDOW; ++i) {
        double delta = wet[i] - clean[i], angle = 6.283185307179586 * hz * i / FS;
        re += delta * cos(angle);
        im += delta * sin(angle);
        energy += delta * delta;
        dry += (double)clean[i] * clean[i];
    }
    assert(energy > dry * 1.e-6 && (!dry || energy < dry));
    return (bleed_measurement){energy / BLEED_WINDOW, 2 * (re * re + im * im) / (BLEED_WINDOW * energy)};
}

static void vt06_bleed_spectrum(int profile)
{
    float clean[BLEED_WINDOW], wet[BLEED_WINDOW];
    held_bleed(profile, 0, 0, 44100, 0, 0, INTERNAL_CARRIER, clean);
    held_bleed(profile, 1, 0, 44100, 0, 0, INTERNAL_CARRIER, wet);
    assert(measure_bleed(clean, wet, 5000).fraction < .05);

    /* With no external signal, the pickup can only carry Breath. */
    held_bleed(profile, 0, 0, 44100, 0, 0, SILENT_INPUT, clean);
    held_bleed(profile, 1, 0, 44100, 0, 0, SILENT_INPUT, wet);
    assert(!memcmp(clean, wet, sizeof clean));
    held_bleed(profile, 0, 0, 44100, 0, 0, BREATH_ONLY, clean);
    held_bleed(profile, 1, 0, 44100, 0, 0, BREATH_ONLY, wet);
    assert(measure_bleed(clean, wet, 5000).fraction < .05);

    /* Legacy Tick automation is silent on both VS-6 models, including with Crosstalk. */
    held_bleed(profile, 1, 0, 44100, 0, 0, INTERNAL_CARRIER, clean);
    held_bleed(profile, 1, 1, 44100, 0, 0, INTERNAL_CARRIER, wet);
    assert(!memcmp(clean, wet, sizeof clean));
}

static void sc02_counter_clock_spectrum(void)
{
    /* Inspect the wet-minus-dry audio at neutral and +/- one octave.
     * Both the fixed engine rate and a slower host can restrict bandwidth. */
    const struct { int shift, host, tracked_note; double hz; } cases[] = {
        {0, 44100, 0, 7934.5703125}, {-12, 32000, 0, 7934.5703125},
        {12, 44100, 0, 7934.5703125}, {12, 12000, 0, 0}, {12, 96000, 84, 7934.5703125}
    };
    float clean[BLEED_WINDOW], wet[BLEED_WINDOW];
    for (unsigned i = 0; i < NELEM(cases); ++i) {
        held_bleed(JV_VTRX_SV02, 0, 0, cases[i].host, cases[i].shift, cases[i].tracked_note, INTERNAL_CARRIER, clean);
        held_bleed(JV_VTRX_SV02, 0, 1, cases[i].host, cases[i].shift, cases[i].tracked_note, INTERNAL_CARRIER, wet);
        if (cases[i].hz)
            assert(measure_bleed(clean, wet, cases[i].hz).fraction > .90);
        else
            assert(!memcmp(clean, wet, sizeof clean));
    }
}

static void vt06_krm_vowels(int profile)
{
    const char *words[] = {"hello", "enter"};
    for (unsigned i = 0; i < NELEM(words); ++i) {
        jv_engine *e = vt06_noise_note(profile, LG_EN, words[i], 32.0 / 127);
        jv_control(e, JV_CTRL_SHIFT, .5);
        float out[JV_BLOCK];
        for (int b = 0; b < 100; ++b) jv_render(e, out);
        assert(sing_phon(&sing[1]) == PH_EH);
        const float *poles = e->votrax[1][0].vs6.hz;
        /* Allow a grid step around the two peaks measured on the tape. */
        assert(fabsf(poles[0] - 595) < 39 && fabsf(poles[1] - 1613) < 112);
        jv_destroy(e);
    }
}

static void vt06_english_codas(int profile)
{
    /* Count actual note-off blocks so a normal AY, a doubled fricative,
     * or a coupling vowel that steals the held nucleus fails here. */
    static const struct { const char *word; unsigned phone, ms; } cases[] = {
        {"air", PH_IH, 30}, {"chair", PH_IH, 30}, {"ray", PH_IH, 80},
        {"clair", PH_IH, 70}, {"eff", PH_F, 80}, {"ess", PH_S, 85}
    };
    for (unsigned i = 0; i < NELEM(cases); ++i) {
        jv_engine *e = vt06_noise_note(profile, LG_EN, cases[i].word, 32.0 / 127);
        int blocks = 0;
        for (int b = 0; b < 360; ++b) {
            if (b == 200) jv_note_off(e, 0, 55, 1);
            float out[JV_BLOCK];
            jv_render(e, out);
            if (sing_phon(&sing[1]) == cases[i].phone) {
                assert(b >= 200);
                ++blocks;
            }
        }
        assert(abs(blocks - (int)sy_ms(cases[i].ms)) <= 2);
        jv_destroy(e);
    }
}

/* Compare the first 20 ms of CH with the preceding R in the noise preset.
 * The manual and SPEAK readers exercise both dorsal frication targets. */
static void vt06_durch_level(int profile, int speak)
{
    jv_engine *e = jv_create();
    assert(e);
    jv_seed(e, 1234);
    jv_control(e, JV_CTRL_VTRX, jv_vtrx_normalized(profile));
    jv_control(e, JV_CTRL_BREATH, 1);
    jv_control(e, JV_CTRL_RESONANCE, .71);
    jv_control(e, JV_CTRL_ARTIC, .344);
    jv_control(e, JV_CTRL_SHIFT, .621);
    jv_control(e, JV_CTRL_RELEASE, .395);
    if (speak) {
        assert(jv_speak_start(e, "durch", LG_DE, NULL, NULL, 1, 0, 43, 102, 1));
    } else {
        jv_text(e, "durch", LG_DE);
        jv_note_on(e, 0, 43, 102, 0, 1);
    }
    double r_power = 0, ch_power = 0;
    int r_blocks = 0, ch_blocks = 0;
    for (int b = 0; b < 500 && ch_blocks < 14; ++b) {
        if (!speak && b == 200) jv_note_off(e, 0, 43, 1);
        float out[JV_BLOCK];
        jv_render(e, out);
        unsigned phone = sing_phon(&sing[1]);
        if (phone != PH_RT && phone != PH_X) continue;
        double energy = 0;
        for (int i = 0; i < JV_BLOCK; ++i) energy += (double)out[i] * out[i];
        if (phone == PH_X) { ch_power += energy; ++ch_blocks; }
        else { r_power += energy; ++r_blocks; }
    }
    assert(r_blocks && ch_blocks == 14 && r_power > 0);
    double ratio = (ch_power / ch_blocks) / (r_power / r_blocks);
    assert(ratio > .25 && ratio < 2);
    jv_destroy(e);
}

static void detached_choir_syllable(void) {
    jv_engine *e = jv_create();
    assert(e);
    jv_seed(e, 1234);
    jv_control(e, JV_CTRL_UNISON, 1);
    jv_control(e, JV_CTRL_UNISON3, 1);
    jv_control(e, JV_CTRL_VOICES, 3.0 / 63);
    jv_control(e, JV_CTRL_CHOIR, .32);
    jv_control(e, JV_CTRL_CHORDS, .5);
    jv_control(e, JV_CTRL_RELEASE, .795);
    jv_control(e, JV_CTRL_PHONEME_GLIDE, .275);
    jv_text(e, "sa re", LG_DE);

    float block[JV_BLOCK];
    jv_note_on(e, 0, 55, 81, 0, 1);
    for (int b = 0; b < 207; ++b) jv_render(e, block);
    assert(sing_phon(&sing[1]) == PH_A);
    jv_note_off(e, 0, 55, 1);
    for (int b = 0; b < 520; ++b) jv_render(e, block);
    assert(jv_active(e) && !jv_held_notes(e));

    jv_note_on(e, 0, 55, 34, 0, 2);
    jv_render(e, block);
    for (int k = 1; k <= 4; ++k) {
        const sing_t *s = e->choir[k].initialized ? &e->choir[k].audible : &sing[k];
        assert(s->nsy == 2 && sing_phon(s) == PH_RT);
        /* The smoothing stages start at the new R, too. */
        assert(abs(s->f[0] - JV_DE_R.f1) < JV_DE_R.f1 / 20);
    }
    jv_destroy(e);
}

/* The white selector must excite SSI-263A frication for standalone consonants. */
static void sc02_native_sibilants(void)
{
    const char *words[] = {"ss", "sch", "zh"};
    const int languages[] = {LG_DE, LG_DE, LG_RU};
    const int codes[] = {SC02_S, SC02_SCH, SC02_J};
    for (unsigned w = 0; w < NELEM(words); ++w) {
        jv_engine *main_voice = jv_create(), *white = jv_create();
        assert(main_voice && white);
        jv_control(white, JV_CTRL_VTRX, 1);
        jv_control(main_voice, JV_CTRL_ARTIC, 1);
        jv_control(white, JV_CTRL_ARTIC, 1);
        jv_text(main_voice, words[w], languages[w]);
        jv_text(white, words[w], languages[w]);
        jv_note_on(main_voice, 0, 48, 100, 0, 1);
        jv_note_on(white, 0, 48, 100, 0, 1);
        double energy = 0, difference = 0;
        int excited = 0;
        for (int b = 0; b < 120; ++b) {
            float a[JV_BLOCK], z[JV_BLOCK];
            jv_render(main_voice, a);
            jv_render(white, z);
            const sc02_voice *sv=&white->sv02[1][0];
            excited |= sv->initialized && sv->command.code==codes[w] && sv->field[SC02_FA].value;
            for (int i=0; i<JV_BLOCK; ++i) {
                energy+=z[i]*z[i];
                difference+=(a[i]-z[i])*(a[i]-z[i]);
            }
        }
        assert(excited && energy > .001 && difference > .001);
        jv_destroy(main_voice);
        jv_destroy(white);
    }
}

/* A single held note exercises both directions of each nasal transition.
 * Switching NAS after the SC-02 tract used to introduce a one-sample spike. */
static void sc02_nasal_transitions(void)
{
    const int phones[] = {PH_A, PH_M, PH_A, PH_N, PH_A, PH_NG, PH_A};
    jv_engine *e = jv_create();
    assert(e);
    jv_seed(e, 24421);
    jv_control(e, JV_CTRL_VTRX, 1);
    jv_control(e, JV_CTRL_FORMANT_TRACK, 0);
    jv_control(e, JV_CTRL_SHIFT, .5);
    jv_text(e, "a m a n a ng a", LG_DE);
    jv_note_on(e, 0, 48, 114, 0, 1);
    float l[JV_BLOCK], r[JV_BLOCK], previous = 0;
    for (unsigned p = 0; p < NELEM(phones); ++p) {
        if (p) jv_follow(e);
        double energy = 0;
        for (int b = 0; b < 124; ++b) {
            jv_render_stereo(e, l, r);
            assert(sing_phon(&sing[1]) == phones[p]);
            if (p && !b) assert(fabsf(l[0] - previous) < .02f);
            previous = l[JV_BLOCK - 1];
            for (int i = 0; i < JV_BLOCK; ++i) energy += l[i] * l[i];
        }
        assert(energy > .01);
    }
    jv_destroy(e);
}

static void sc01_rom_clocks(void)
{
    /* CH and SH share targets, but reach their noise delay at 32.55 and
     * 53.55 ms. FC has already moved while the old FA is still held. */
    const unsigned codes[] = {0x10, 0x11};
    const unsigned noise_ticks[] = {651, 1071};
    for (int p=0; p<2; ++p) {
        sc01_chip c={0};
        sc01_start_voice(&c, sc01_map[PH_A], 1, 12);
        sc01_begin(&c, (sc01_command){1,0,codes[p]});
        for (unsigned i=1; i<noise_ticks[p]; ++i) sc01_tick(&c,256,160);
        assert(c.ticks==6 && c.current.fa==0 && c.latched.fc>0);
        assert((c.current.va==240)==(p==0));
        sc01_tick(&c,256,160);
        assert(c.ticks==7);
        for (int i=0; i<16; ++i) sc01_tick(&c,256,160);
        assert(c.current.fa>0);
    }
    sc01_chip c={0};
    sc01_start_voice(&c,0x1f,0,0);
    sc01_begin(&c,(sc01_command){1,0,0x1f}); /* S */
    /* All 32767 non-locking noise states form one cycle. */
    for (int i=1; i<32767; ++i) { sc01_tick(&c,256,160); assert(c.noise!=0 && c.noise!=0x7fff); }
    sc01_tick(&c,256,160);
    assert(c.noise==0 && c.feedback && c.latched.fa==15 && c.attenuation==0);
    uint8_t pitch=c.pitch;
    sc01_begin(&c,(sc01_command){2,0,0x2a}); /* T inherits the S drive */
    assert(c.pitch==pitch && c.noise==0 && c.latched.fa==15);
    for (int i=0; i<185; ++i) sc01_tick(&c,256,160);
    assert(!c.closure && !c.attenuation);
    for (int i=0; i<28; ++i) sc01_tick(&c,256,160);
    assert(c.closure && c.attenuation==28 && c.latched.fa==15);
    c.noise=0x7fff; c.feedback=1;
    sc01_tick(&c,256,160);
    assert(c.noise==0x7ffe);

    /* The CH noise arm of F2 has a small DC gain and unit Nyquist gain. */
    sc01_shelf h=sc01_injection(22,1,1);
    assert(fabsf((h.b0+h.b1)/(1-h.a1)-.00844394f)<1.e-5f);
    assert(fabsf((h.b0-h.b1)/(1+h.a1)-1)<1.e-5f);
}

static void sc01_speak_commands(void)
{
    jv_engine *e=jv_create();
    assert(e);
    jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(JV_VTRX_SV01));
    jv_control(e,JV_CTRL_ARTIC,1);
    jv_control(e,JV_CTRL_BREATH,0);
    assert(jv_speak_start(e,"cha sha sta |80 a a",LG_EN,NULL,NULL,1,0,48,105,1));
    float audio[JV_BLOCK];
    unsigned previous=UINT32_MAX, previous_code=SC01_STOP;
    int ch_strobes=0, ch_release=0, ch_noise=0, sh_noise=0, t_closed=0, pause=0, repeated=0;
    double ch_energy=0;
    for (unsigned block=0; e->speak.count; ++block) {
        assert(block<2000);
        jv_render(e,audio);
        if (!e->speak.count) break;
        const sc01_chip *c=&e->votrax[1][0].sc01.chip;
        assert(c->audio_clock==((uint64_t)(block+1)*CTL*SC01_CLOCK)%FS);
        unsigned code=c->command.code;
        if (c->command.id!=previous) {
            if (code==0x10) ++ch_strobes;
            if (code==previous_code) ++repeated;
            previous=c->command.id;
            previous_code=code;
        }
        if (code==0x10) {
            ch_release |= e->speak.events[e->speak.index].stage!=0;
            ch_noise |= c->latched.fa!=0;
            for (int i=0; i<JV_BLOCK; ++i) ch_energy+=(double)audio[i]*audio[i];
        }
        if (code==0x11) sh_noise |= c->latched.fa!=0;
        if (code==0x2a) t_closed |= c->attenuation==28 && c->latched.fa!=0;
        if (code==SC01_PA0) pause=1;
    }
    assert(ch_strobes==1 && ch_release && ch_noise && ch_energy>.001);
    assert(sh_noise && t_closed && pause && repeated==1);
    jv_destroy(e);
}

static void assert_sc01_trace(const char *input, const uint8_t *expected, unsigned count)
{
    jv_engine *e=jv_create();
    assert(e);
    jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(JV_VTRX_SV01));
    char packed[JV_LYRIC_BYTES]={0};
    if (input[0]=='[') {
        assert(jv_pack_phonemes(input,(unsigned)strlen(input),JV_VTRX_SV01,packed,sizeof packed-1)>0);
        input=packed;
    }
    assert(jv_speak_start(e,input,LG_EN,NULL,NULL,1,0,48,100,1));
    uint32_t last=UINT32_MAX;
    unsigned seen=0;
    float audio[CTL];
    while (e->speak.count) {
        jv_render(e,audio);
        if (!e->speak.count) break;
        sc01_command cmd=e->votrax[1][0].sc01.chip.command;
        if (cmd.id==last) continue;
        assert(seen<count && cmd.code==(expected[seen]&63) && cmd.inflection==(expected[seen]>>6));
        last=cmd.id;
        ++seen;
    }
    assert(seen==count);
    jv_destroy(e);
}

static void sc01_port_writes(void)
{
    /* mot505's Wizard of Wor p30, p28 and the end of p32. */
    const uint8_t ready[]={0x1c,0x3b,0x2a,0x2b,0x3b,0x1e,0x29,0x3e};
    const uint8_t find_me[]={0x1d,0x55,0x49,0x69,0x0d,0x1e,0x0c,0x2c,0x3c,0x3e};
    const uint8_t chest[]={0x2a,0x10,0x3b,0x1f,0x2a,0x3e};
    assert_sc01_trace("[HEX 1C 3B 2A 2B 3B 1E 29 3E]",ready,NELEM(ready));
    assert_sc01_trace("[hex 1d 55 49 69 0d 1e 0c 2c 3c 3e]",find_me,NELEM(find_me));
    assert_sc01_trace("[HEX 2A 10 3B 1F 2A 3E]",chest,NELEM(chest));
    const uint8_t edges[]={0x00,0x00,0x83,0xfe,0xff,0xff,0x20};
    assert_sc01_trace("[HEX 00 00 83 FE FF FF 20]",edges,NELEM(edges));
    const uint8_t names[]={0x05,0x06,0x10,0x1a,0x1e,0x1a,0x2a,0x10};
    assert_sc01_trace("[A2 A1 CH J D J T CH]",names,NELEM(names));
    char packed[32]={0};
    const char *invalid[]={"[HEX]","[HEX ]","[HEX 0]","[HEX 0G]","[HEX 1234]","[HEX 20 / 20]"};
    for (unsigned i=0;i<NELEM(invalid);++i)
        assert(!jv_pack_phonemes(invalid[i],(unsigned)strlen(invalid[i]),JV_VTRX_SV01,packed,sizeof packed));
    assert(!jv_pack_phonemes("[HEX 00 FF]",11,JV_VTRX_SV01,packed,9));
    assert(!jv_pack_phonemes("[HEX 00 FF]",11,JV_VTRX_SV02,packed,sizeof packed));

    jv_engine *e=jv_create(); assert(e);
    jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(JV_VTRX_SV01));
    const char *vowel="[HEX 20 60 A0 E0]";
    int n=jv_pack_phonemes(vowel,(unsigned)strlen(vowel),JV_VTRX_SV01,packed,sizeof packed-1);
    assert(n>0); packed[n]=0;
    assert(jv_speak_start(e,packed,LG_EN,NULL,NULL,1,0,48,100,1));
    assert(e->speak.count==4);
    uint32_t phase_step[4]={0};
    float audio[CTL];
    for (unsigned i=0;i<4;++i) {
        /* Row 20 has duration field 58: sixteen 233-tick intervals per strobe. */
        unsigned end=(unsigned)lround((i+1)*16.*233*FS/(SC01_CLOCK*CTL));
        assert(e->speak.events[i].end==end);
        while (e->speak.block<end) {
            uint32_t before=trk[1].voice.history.phase;
            jv_render(e,audio);
            phase_step[i]=trk[1].voice.history.phase-before;
        }
        unsigned base=226+2*sc01_rom[0x20].f1;
        assert(fabs((double)phase_step[i]/phase_step[0]-(double)base/(base-32*i))<.001);
    }
    char prefixed[64]="/200";
    memcpy(prefixed+4,packed,n);
    assert(jv_pack_phonemes("[HEX 20]",8,JV_VTRX_SV01,prefixed+4+n,sizeof prefixed-5-n)>0);
    assert(jv_speak_start(e,prefixed,LG_EN,NULL,NULL,1,0,48,100,1));
    assert(e->speak.count==5);
    for (unsigned i=0;i<5;++i) {
        unsigned intervals=i==4 ? 9 : (i+1)*2;
        assert(e->speak.events[i].end==(unsigned)lround(intervals*16.*233*FS/(SC01_CLOCK*CTL)));
    }
    jv_reset(e);
    jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(JV_VTRX_SV01));
    jv_text(e,packed,LG_EN);
    for (int i=0;i<4;++i) {
        jv_note_on(e,0,48+i,100,0,10+i);
        jv_render(e,audio);
        int k=1;
        while (k<=JV_MAX_VOICES && e->ids[k]!=10+i) ++k;
        assert(k<=JV_MAX_VOICES);
        sc01_command cmd=e->votrax[k][0].sc01.chip.command;
        assert(cmd.code==0x20 && cmd.inflection==i);
    }
    jv_reset(e);
    jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(JV_VTRX_SV01));
    n=jv_pack_phonemes("[HEX 2A]",8,JV_VTRX_SV01,packed,sizeof packed-1);
    assert(n>0); packed[n]=0;
    jv_text(e,packed,LG_EN);
    jv_note_on(e,0,48,100,0,1);
    for (int b=0;b<300;++b) {
        jv_render(e,audio);
        assert(e->votrax[1][0].sc01.chip.command.code==0x2a);
    }
    jv_destroy(e);
}

static void sc01_english_affricates(void)
{
    jv_engine *e=jv_create(); assert(e);
    const char *word[]={"chest","punch","juice"};
    float audio[CTL];
    for (unsigned i=0;i<NELEM(word);++i) for (int speak=0;speak<=1;++speak) {
        jv_reset(e);
        jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(JV_VTRX_SV01));
        if (speak) assert(jv_speak_start(e,word[i],LG_EN,NULL,NULL,1,0,48,100,1));
        else {
            jv_text(e,word[i],LG_EN);
            jv_note_on(e,0,48,100,0,1);
        }
        unsigned phone=i==2 ? PH_J : PH_CH, stages=0;
        for (int b=0;b<600;++b) {
            if (!speak && b==150) jv_note_off(e,0,48,1);
            jv_render(e,audio);
            if (speak && !e->speak.count) break;
            if (sing_phon(&sing[1])!=phone) continue;
            unsigned stage=sing[1].st;
            uint8_t code=stage ? (i==2 ? 0x1a : 0x10) : (i==2 ? 0x1e : 0x2a);
            assert(e->votrax[1][0].sc01.chip.command.code==code);
            if (stage) assert(stages&1);
            stages|=1u<<stage;
        }
        assert(stages==3);
    }
    jv_destroy(e);
}

static void sc01_voiced_transition(void)
{
    jv_engine *e = jv_create();
    assert(e);
    jv_control(e, JV_CTRL_VTRX, 2. / 3);
    jv_text(e, "a i", LG_DE);
    jv_note_on(e, 0, 48, 114, 0, 1);
    float block[JV_BLOCK];
    for (int b = 0; b < 8; ++b) jv_render(e, block);
    assert(e->votrax[1][0].sc01.chip.latched.va == 15); /* short MIDI attack */
    jv_follow(e);
    for (int b = 0; b < 36; ++b) {
        jv_render(e, block);
        assert(sing_phon(&sing[1]) == PH_I);
        assert(e->votrax[1][0].sc01.chip.latched.va == 15); /* both ROM targets are 15 */
    }
    /* Switch a running chip to stereo Ext In. At full Breath its noise and
     * filter histories must continue in phase across both channels. */
    jv_control(e,JV_CTRL_BREATH,1);
    jv_control(e,JV_CTRL_EXT_INPUT,1);
    float impulse[JV_BLOCK]={1}, silence[JV_BLOCK]={0}, right[JV_BLOCK];
    for (int b=0; b<20; ++b) {
        jv_render_input(e,impulse,silence,block,right);
        assert(!memcmp(block,right,sizeof block));
    }
    jv_destroy(e);
}

/* The ROM T closes even with its noise DAC charged. Verify an actual burst
 * at the reader's release, for MIDI codas as well as a SPEAK phrase end. */
/* A shared dry panel setting can coexist with a modulated interval on a
 * different MIDI channel. Removing the route must let its gain decay. */
static void divide_chord_modulation(void)
{
    jv_engine *e = jv_create();
    assert(e);
    jv_mod_config config;
    jv_mod_defaults(&config);
    config.slots[0] = (jv_mod_slot){JV_MS_AFTERTOUCH, JV_CTRL_DIVIDE + 1, .5f};
    jv_mod_configure(e, &config);
    jv_text(e, "a", LG_RU);
    jv_note_on(e, 0, 60, 100, 0, 1);
    jv_note_on(e, 1, 67, 100, 1, 2);
    jv_mod_aftertouch(e, 1, 1);
    float out[JV_BLOCK];
    jv_render(e, out);
    float fifth = e->divide[2].fifth;
    assert(e->divide[1].valid && e->divide[1].fifth == 0 && fifth > 0);
    config.slots[0].amount = 0;
    jv_mod_configure(e, &config);
    jv_render(e, out);
    assert(e->divide[1].fifth == 0 && e->divide[2].fifth > 0 && e->divide[2].fifth < fifth);
    jv_destroy(e);
}

static void russian_word_readings(void)
{
    static const struct {
        const char *text;
        unsigned syllables;
        uint8_t phones[9];
    } cases[] = {
        {"", 0, {0}},
        {"ugol", 2, {SYB|PH_U, SYB|PH_G, PH_O, PH_L}},
        {"ugol'", 2, {SYB|PH_U, SYB|PH_G, PH_O, PH_RU_L}},
        {"lya", 1, {SYB|PH_RU_L, PH_AE}},
        {"pyat'", 1, {SYB|PH_RU_P, PH_AE, PH_RU_T}},
        {"pogulyat'", 3, {SYB|PH_P, PH_O, SYB|PH_G, PH_U, SYB|PH_RU_L, PH_AE, PH_RU_T}},
        {"pomyataya", 4, {SYB|PH_P, PH_O, SYB|PH_RU_M, PH_AE, SYB|PH_T, PH_A, SYB|PH_Y, PH_A}},
        {"ya", 1, {SYB|PH_Y, PH_A}},
        {"l'ya", 1, {SYB|PH_RU_L, PH_Y, PH_A}},
        {"s''el", 1, {SYB|PH_S, PH_Y, PH_E, PH_L}},
        {"shch", 1, {SYB|PH_RU_SHCH}},
        {"shchya", 1, {SYB|PH_RU_SHCH, PH_AE}},
        {"sad", 1, {SYB|PH_S, PH_A, PH_D}},
        {"raz", 1, {SYB|PH_RR, PH_A, PH_Z}},
        {"apla", 2, {SYB|PH_A, SYB|PH_P, PH_L, PH_A}},
        {"aplya", 2, {SYB|PH_A, PH_P, SYB|PH_RU_L, PH_AE}},
        {"aaa", 3, {SYB|PH_A, SYB|PH_A, SYB|PH_A}}
    };
    uint8_t phones[SW_MAX];
    uint32_t syllables;
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        unsigned expected = 0;
        while (cases[i].phones[expected]) ++expected;
        unsigned count = ru_read_word(cases[i].text, (unsigned)strlen(cases[i].text), phones, &syllables);
        assert(count == expected && syllables == cases[i].syllables);
        assert(!memcmp(phones, cases[i].phones, count));
    }
    char full[SW_MAX + 2];
    memset(full, 'a', sizeof full);
    memcpy(full + SW_MAX - 2, "yo", 2);
    assert(ru_read_word(full, SW_MAX, phones, &syllables) == SW_MAX);
    assert(syllables == SW_MAX - 1 && phones[SW_MAX-2] == (SYB|PH_Y) && phones[SW_MAX-1] == PH_O);
    memcpy(full + SW_MAX - 2, "ayo", 3);
    assert(ru_read_word(full, SW_MAX + 1, phones, &syllables) == SW_MAX - 1);
    assert(syllables == SW_MAX - 1 && phones[SW_MAX-2] == (SYB|PH_A));
}

/* The two lyric clocks intentionally have different timings. These block
 * boundaries were measured at the normal Speech Rate before the stop port. */
static void russian_stop_onsets(void)
{
    static const struct {
        const char *word;
        int consonant, burst[2], air[2], vowel[2];
    } cases[] = {
        {"ta", PH_T, {29, 24}, {34, 27}, {37, 30}},
        {"ka", PH_K, {31, 27}, {36, 31}, {39, 34}},
        {"da", PH_D, {19, 20}, {-1, -1}, {24, 24}}
    };
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        for (int model = 0; model < JV_VTRX_COUNT; ++model) {
            if (!jv_voice_available(model)) continue;
            for (int speak = 0; speak <= 1; ++speak) {
                jv_engine *e = jv_create();
                assert(e);
                jv_seed(e, 123);
                jv_control(e, JV_CTRL_VTRX, jv_vtrx_normalized(model));
                jv_control(e, JV_CTRL_ARTIC, 1);
                jv_control(e, JV_CTRL_SPEECH_RATE, 32. / 127.);
                if (speak) {
                    assert(jv_speak_start(e, cases[i].word, LG_RU, NULL, NULL, 1, 0, 60, 100, 1));
                } else {
                    jv_text(e, cases[i].word, LG_RU);
                    jv_note_on(e, 0, 60, 100, 0, 1);
                }

                /* The VS-6 MIDI onset in "ta" is word-internal. These three
                 * boundaries are the reference from main at e182d90. */
                int short_t = !speak && cases[i].consonant == PH_T && jv_is_vs6(model);
                int burst_block = short_t ? 17 : cases[i].burst[speak];
                int air_block = short_t ? 22 : cases[i].air[speak];
                int vowel_block = short_t ? 25 : cases[i].vowel[speak];
                double vowel_energy = 0;
                for (int b = 0; b < vowel_block + 12; ++b) {
                    float out[JV_BLOCK];
                    jv_render(e, out);
                    int vowel = b >= vowel_block;
                    int stage = STOP_CLOSURE;
                    if (!vowel && b >= burst_block) stage = STOP_BURST;
                    if (!vowel && air_block >= 0 && b >= air_block)
                        stage = STOP_ASPIRATION;
                    assert(sing[1].st == stage);
                    assert(sing_phon(&sing[1]) == (vowel ? PH_A : cases[i].consonant));
                    if (vowel) {
                        for (int n = 0; n < JV_BLOCK; ++n) vowel_energy += out[n] * out[n];
                    }
                }
                assert(isfinite(vowel_energy) && vowel_energy > 0);
                jv_destroy(e);
            }
        }
    }
}

static void chip_final_stop(int profile, int automatic, double release)
{
    jv_engine *e=jv_create();
    assert(e);
    jv_seed(e,23);
    jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(profile));
    jv_control(e,JV_CTRL_ARTIC,1);
    jv_control(e,JV_CTRL_SPEECH_RATE,32./127);
    jv_control(e,JV_CTRL_RELEASE,release);
    if (automatic) {
        assert(jv_speak_start(e,"sieben acht",LG_DE,NULL,NULL,1,0,50,105,1));
    } else {
        jv_text(e,"acht",LG_DE);
        jv_note_on(e,0,50,105,0,1);
    }
    double vowel=0, burst=0, tail=0;
    unsigned vowel_blocks=0, burst_blocks=0;
    for (int b=0; b<680; ++b) {
        if (!automatic && b==150) jv_note_off(e,0,50,1);
        float audio[CTL];
        jv_render(e,audio);
        const sing_t *s=sing_view(&trk[1]);
        int in_word=automatic ? e->speak.count!=0 : trk[1].voice.active;
        unsigned phone=sing_phon(s);
        double power=0;
        for (int i=0; i<CTL; ++i) power+=(double)audio[i]*audio[i];
        if (in_word && phone==PH_A) { vowel+=power; ++vowel_blocks; }
        if (in_word && phone==PH_T && s->st) { burst+=power; ++burst_blocks; }
        if (b>=650) tail+=power;
    }
    assert(vowel_blocks && burst_blocks && vowel>0);
    assert(burst/burst_blocks > (vowel/vowel_blocks)*.0001); /* above −40 dB relative to A */
    assert(tail < burst*1.e-5); /* a long Release must not latch the noise */
    jv_destroy(e);
}

static void sc01_reopen_after_d(void)
{
    jv_engine *e=jv_create();
    assert(e);
    jv_seed(e,23);
    jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(JV_VTRX_SV01));
    jv_control(e,JV_CTRL_ARTIC,1);
    assert(jv_speak_start(e,"drei",LG_DE,NULL,NULL,1,0,50,105,1));
    float step=0, vowel=0, previous=0;
    while (e->speak.count) {
        float audio[CTL];
        jv_render(e,audio);
        unsigned phone=sing_phon(&sing[1]);
        for (int i=0; i<CTL; ++i) {
            if (phone==PH_D || phone==PH_RT) step=fmaxf(step,fabsf(audio[i]-previous));
            if (phone==PH_A) vowel=fmaxf(vowel,fabsf(audio[i]));
            previous=audio[i];
        }
    }
    assert(step>0 && vowel>.01f && step<.20f*vowel);
    jv_destroy(e);
}

/* The SC-01 tract must respond to the same articulation controls as the
 * main voice: Lisp shifts frication, Smear moves vowels, Clarity gates noise. */
static void sc01_articulation_controls(void)
{
    const int controls[] = {JV_CTRL_HISS, JV_CTRL_SMEAR, JV_CTRL_ARTIC};
    const char *words[] = {"ss", "aa", "ss"};
    for (int test = 0; test < 3; ++test) {
        jv_engine *a = jv_create(), *b = jv_create();
        assert(a && b);
        jv_engine *engines[] = {a, b};
        for (int k = 0; k < 2; ++k) {
            jv_seed(engines[k], 1234);
            jv_control(engines[k], JV_CTRL_VTRX, 2. / 3);
            jv_control(engines[k], JV_CTRL_ARTIC, 1);
            jv_control(engines[k], controls[test], k ? 0 : (test == 2 ? 1 : .5));
            jv_text(engines[k], words[test], LG_EN);
            jv_note_on(engines[k], 0, 60, 100, 0, 1);
        }
        double difference = 0, energy_a = 0, energy_b = 0;
        for (int block = 0; block < 150; ++block) {
            float x[JV_BLOCK], y[JV_BLOCK];
            jv_render(a, x); jv_render(b, y);
            for (int i = 0; i < JV_BLOCK; ++i) {
                assert(isfinite(x[i]) && isfinite(y[i]));
                difference += (x[i] - y[i]) * (x[i] - y[i]);
                energy_a += x[i] * x[i]; energy_b += y[i] * y[i];
            }
        }
        assert(energy_a > .001 && difference > .001);
        if (test == 2) assert(energy_b < energy_a * .01);
        jv_destroy(a); jv_destroy(b);
    }
    /* Returning Lisp to the centre must retire the extra noise filters. */
    jv_engine *e = jv_create();
    assert(e);
    jv_control(e, JV_CTRL_VTRX, 2. / 3);
    jv_control(e, JV_CTRL_HISS, 0);
    jv_text(e, "ss", LG_EN);
    jv_note_on(e, 0, 60, 100, 0, 1);
    float output[JV_BLOCK];
    for (int b = 0; b < 100; ++b) jv_render(e, output);
    assert(e->votrax[1][0].sc01.split_noise);
    jv_control(e, JV_CTRL_HISS, .5);
    for (int b = 0; b < 400; ++b) {
        jv_render(e, output);
        for (int i = 0; i < JV_BLOCK; ++i) assert(isfinite(output[i]));
    }
    assert(!e->votrax[1][0].sc01.split_noise);
    jv_destroy(e);
}

static void test_score(jv_speak_plan *plan, const char *text, const uint16_t *speeds,
                       int language, double rate)
{
    jv_speak_score *score=jv_speak_prepare(text,language,NULL,speeds,JV_VTRX_OFF);
    assert(score);
    speak_schedule(plan,score,rate);
    jv_speak_free(score);
}

static void speak_timing_tables(void)
{
    jv_speak_plan plan;
    const double block_ms=1000.*JV_BLOCK/JV_SAMPLE_RATE;
    const char *lines[]={"da da","da, da","da   da","da. da!","da - da","da | da","|200 da |5000"};
    const unsigned gaps[]={0,120,0,220,160,180,5200};
    for (unsigned i=0;i<NELEM(lines);++i) for (unsigned speed=1;speed<=3;++speed) {
        double rate=speed*.5;
        test_score(&plan,lines[i],NULL,LG_RU,rate);
        unsigned silence=0, pauses=0;
        for (unsigned j=0;j<plan.count;++j) if (plan.events[j].pause) {
            silence+=plan.events[j].end-(j ? plan.events[j-1].end : 0);
            ++pauses;
        }
        assert(plan.count && fabs(silence*block_ms-gaps[i]*(i==6 ? 1 : rate))<=(pauses+1)*block_ms);
    }
    test_score(&plan,"|5000 ? !",NULL,LG_RU,1);
    assert(!plan.count);
    test_score(&plan,"ich Buch",NULL,LG_DE,1);
    unsigned ich=0,ach=0;
    for(unsigned i=0;i<plan.count;++i)if(plan.events[i].phone==PH_X) {
        ich+=plan.events[i].ich!=0;ach+=plan.events[i].ich==0;
    }
    assert(ich==1 && ach==1);
}

static void english_pronunciations(void)
{
    static const uint8_t creates[] = {SYB|PH_K, PH_RA, PH_I, SYB|PH_E, PH_IH, PH_T, PH_S};
    static const uint8_t radioactive[] = {
        SYB|PH_RA, PH_E, PH_IH, SYB|PH_D, PH_I, SYB|PH_O, PH_UH,
        SYB|PH_AE, PH_K, SYB|PH_T, PH_IH, PH_V
    };
    uint8_t phones[SW_MAX];
    uint32_t syllables;
    static const uint8_t decay[] = {SYB|PH_D, PH_I, SYB|PH_K, PH_E, PH_IH};
    assert(jv_word_base(LG_EN,"decay",5,phones,&syllables)==sizeof decay);
    assert(syllables==2 && !memcmp(phones,decay,sizeof decay));
    assert(jv_word_base(LG_EN,"creates",7,phones,&syllables)==sizeof creates);
    assert(syllables==2 && !memcmp(phones,creates,sizeof creates));
    assert(jv_word_base(LG_EN,"radioactive",11,phones,&syllables)==sizeof radioactive);
    assert(syllables==5 && !memcmp(phones,radioactive,sizeof radioactive));

    jv_speak_plan plan;
    test_score(&plan,"creates",NULL,LG_EN,1);
    // /eɪ/ has one VT06 diphthong weight with a 2:1 split between targets.
    unsigned first=0, second=0;
    for (unsigned i=1;i<plan.count;++i) {
        unsigned blocks=plan.events[i].end-plan.events[i-1].end;
        if (plan.events[i].phone==PH_E) first=blocks;
        if (plan.events[i].phone==PH_IH) second=blocks;
    }
    assert(second && abs((int)first-2*(int)second)<=2);
}

static void russian_dictionary(void)
{
    const ru_word *ru_dictionary = jv_dictionaries()->ru;
    assert(jv_dictionaries()->ru_count==2003);
    unsigned marked=0, exceptions=0;
    for (unsigned i=0;i<jv_dictionaries()->ru_count;++i) {
        const ru_word *entry=&ru_dictionary[i];
        unsigned len=(unsigned)strlen(entry->key);
        assert(len<sizeof sing[0].w && ru_lookup(entry->key,len)==entry);
        assert(!i || strcmp(ru_dictionary[i-1].key,entry->key)<0);
        assert(entry->stress<=entry->vowels && (entry->stress!=0)==(entry->vowels!=0));
        marked+=entry->stress!=0;
        exceptions+=entry->reading!=NULL;
        const char *reading=entry->reading ? entry->reading : entry->key;
        uint8_t baseline[SW_MAX], actual[SW_MAX];
        unsigned expected_ns, ns;
        unsigned n=sy_rule_word(LG_RU,reading,(unsigned)strlen(reading),baseline,&expected_ns);
        assert(sy_resolve_word(LG_RU,entry->key,len,JV_VTRX_OFF,actual,&ns)==n);
        assert(ns==expected_ns);
        unsigned syllable=0;
        for (unsigned j=0;j<n;++j) {
            if (baseline[j]&SYB) ++syllable;
            if (actual[j]==baseline[j]) continue;
            assert(j && (actual[j]&SYB)==(baseline[j]&SYB));
            unsigned prev=baseline[j-1]&63u, from=baseline[j]&63u, to=actual[j]&63u;
            if (prev==PH_ZH || prev==PH_SH || prev==PH_TS)
                assert((from==PH_I && to==PH_UH) || (from==PH_E && to==PH_EH));
            else
                assert(from==PH_E && to==PH_IH && syllable!=entry->stress &&
                       entry->stress && jv_phon(LG_RU,prev)->place==PL_PAL);
        }
        if (entry->stress) assert(ns==entry->vowels);
    }
    assert(marked==2000 && exceptions==20);
    assert(ru_lookup("belyj",5)->stress==1);
    assert(!ru_lookup("chtoto",6) && !strcmp(ru_lookup("chto",4)->reading,"shto"));
    for (int model=0;model<JV_VTRX_COUNT;++model) {
        jv_speak_score *score=jv_speak_prepare("chto moloko molotok akula allo",LG_RU,NULL,NULL,model);
        assert(score && score->count && score->steps[0].sound.phone==PH_SH);
        const unsigned first[]={5,12,20,26}, stress[]={3,3,2,2};
        unsigned vowels[]={0,0,0,0};
        for (unsigned i=0;i<score->count;++i) {
            const jv_speak_event *ev=&score->steps[i].sound;
            if (ev->pause || !ph_vowel(ev->phone)) continue;
            for (unsigned w=0;w<4;++w)
                if (ev->first==first[w]) {
                    ++vowels[w];
                    assert((ev->gain>1)==(vowels[w]==stress[w]));
                }
        }
        assert(vowels[0]==3 && vowels[1]==3 && vowels[2]==3 && vowels[3]==2);
        jv_speak_free(score);
    }
}

/* Each linguistic RU phone must reach the chip's actual tract registers. */
static void russian_chip_tracts(void)
{
    jv_engine *e=jv_create();
    float audio[CTL];
    for (int model=JV_VTRX_SV01;model<=JV_VTRX_SV02;++model) {
        if (!jv_voice_available(model)) continue;
        unsigned checked=0;
        for (unsigned ph=0;ph<PH_COUNT;++ph) {
            const phon_t *p=jv_ru_profile(ph);
            if (!p) continue;
            ++checked;
            char group[32], packed[32]={0};
            snprintf(group,sizeof group,"[PH %s]",common_names[ph]);
            assert(jv_pack_phonemes(group,(unsigned)strlen(group),model,packed,sizeof packed-1)>0);
            jv_reset(e);
            jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(model));
            jv_text(e,packed,LG_RU);
            jv_note_on(e,0,48,100,0,1);
            jv_render(e,audio);
            assert(sing_phon(&sing[1])==ph);
            if (model==JV_VTRX_SV01) {
                const sc01_chip *c=&e->votrax[1][0].sc01.chip;
                assert(c->tract_f1==sc01_nearest(vtrx_f1,p->f1) &&
                       c->tract_f2==sc01_nearest(vtrx_f2,p->f2) &&
                       c->tract_f3==sc01_nearest(vtrx_f3,p->f3));
                if (ph==PH_L || ph==PH_RU_L) assert(c->voice_target==(p->av>>4));
            } else {
                const sc02_voice *v=&e->sv02[1][0];
                assert(v->ru_tract && v->field[SC02_F1].target==sc02_formant_code(0,p->f1) &&
                       v->field[SC02_F2].target==sc02_formant_code(1,p->f2) &&
                       v->field[SC02_F34].target==sc02_formant_code(2,p->f3));
                if (ph==PH_L || ph==PH_RU_L) assert(v->field[SC02_VA].target==(p->av>>4));
            }
        }
        assert(checked==29); /* 11 vowels, L, CH, 15 palatalized consonants and Щ */
        char raw[16]={0};
        assert(jv_pack_phonemes("[UH]",4,model,raw,sizeof raw-1)>0);
        jv_reset(e);
        jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(model));
        jv_text(e,raw,LG_RU);
        jv_note_on(e,0,48,100,0,1);
        jv_render(e,audio);
        if (model==JV_VTRX_SV01)
            assert(e->votrax[1][0].sc01.chip.tract_f2==sc01_rom[sc01_map[PH_UH]].f2);
        else
            assert(!e->sv02[1][0].ru_tract && e->sv02[1][0].field[SC02_F2].target==(sc02_rom[SC02_UH][1]>>4));
    }
    jv_destroy(e);
}

static void french_fallback_words(void)
{
    static const struct {
        const char *word;
        uint8_t syllables, count, phones[6];
    } cases[] = {
        {"beaus", 1, 2, {SYB|PH_B, PH_O}},
        {"foeuchat", 2, 4, {SYB|PH_F, PH_ER, SYB|PH_SH, PH_A}},
        {"gnou", 1, 2, {SYB|PH_NY, PH_U}},
        {"je~d", 1, 3, {SYB|PH_ZH, PH_E, PH_NM}},
        {"choix", 1, 3, {SYB|PH_SH, PH_W, PH_A}},
        {"e", 1, 1, {SYB|PH_E}},
        {"sx", 1, 1, {SYB|PH_S}},
    };
    uint8_t phones[SW_MAX];
    uint32_t syllables;
    for (unsigned i = 0; i < NELEM(cases); ++i) {
        const char *word = cases[i].word;
        assert(sy_rule_word(LG_FR, word, (unsigned)strlen(word), phones, &syllables) == cases[i].count);
        assert(syllables == cases[i].syllables);
        assert(!memcmp(phones, cases[i].phones, cases[i].count));
    }
    /* A caller can pass a prefix without a terminating NUL. */
    assert(sy_rule_word(LG_FR, "oeu", 2, phones, &syllables) == 1);
    assert(phones[0] == (SYB|PH_O) && syllables == 1);
}

static void french_dictionary_playback(void)
{
    const int index=jv_fr_find("bonjour",7,NULL);
    assert(index>=0);
    char word[JV_FR_WORD_BYTES+1]={0};
    jv_fr_encode(word,(unsigned)index,'a');
    jv_engine *e=jv_create();
    assert(e);
    for (int model=0;model<JV_VTRX_COUNT;++model) {
        jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(model));
        for (int mode=0;mode<2;++mode) {
            jv_control(e,JV_CTRL_NEWSPEAK,mode);
            jv_text(e,word,LG_FR);
            jv_note_on(e,0,60,100,0,1);
            assert(sing[0].wns==(mode ? 6 : 2));
            assert((sing_w[0].wph[0]&63)==PH_B);
            jv_note_off(e,0,60,1);
        }
        jv_speak_score *score=jv_speak_prepare(word,LG_FR,NULL,NULL,model);
        assert(score && score->count && score->steps[0].sound.phone==PH_B);
        jv_speak_free(score);
    }
    jv_destroy(e);
}

static void german_base_dictionary(void)
{
    const dict_data *bank = jv_dictionaries();
    assert(bank->de_count == 2000);
    for (size_t i = 0; i < bank->de_count; ++i) {
        const de_word *w = &bank->de[i];
        unsigned len = (unsigned)strlen(w->key);
        assert(len <= sy_manual_word_bytes(LG_DE));
        assert(!i || strcmp(bank->de[i-1].key,w->key)<0);
        assert(de_base_lookup(LG_DE,0,w->key,len) == w);
        uint8_t expected[SW_MAX], actual[SW_MAX];
        unsigned ns, n = lex_transcribe(w->phones,expected,&ns);
        assert(n && w->stress && w->stress <= ns);
        for (unsigned j = 0; j < n; ++j) {
            if ((w->ich_mask >> j) & 1u) assert((expected[j]&63) == PH_X);
            if ((w->long_vowel_mask >> j) & 1u) assert(ph_vowel(expected[j]&63));
        }
        if (lex_lookup(LG_DE,w->key,len)) continue; /* manual overrides tested separately */
        for (int model = 0; model < JV_VTRX_COUNT; ++model) {
            unsigned syllables;
            assert(sy_resolve_word(LG_DE,w->key,len,model,actual,&syllables)==n);
            assert(syllables == ns && !memcmp(actual,expected,n));
        }
    }
    for (int model = 0; model < JV_VTRX_COUNT; ++model) {
        uint8_t pulsare[SW_MAX], quasare[SW_MAX];
        unsigned syllables;
        unsigned p = sy_resolve_word(LG_DE,"pulsare",7,model,pulsare,&syllables);
        assert(syllables==3 && p>=2 && pulsare[p-2]==(SYB|PH_RT) && pulsare[p-1]==PH_E);
        unsigned q = sy_resolve_word(LG_DE,"quasare",7,model,quasare,&syllables);
        assert(syllables==3 && q>=2 && !memcmp(quasare+q-2,pulsare+p-2,2));
        /* Both X positions in wichtig are palatal; the X in Buch is velar. */
        jv_speak_score *score = jv_speak_prepare("wichtig buch million",LG_DE,NULL,NULL,model);
        assert(score);
        unsigned palatal=0, velar=0, stressed=0;
        for (unsigned i=0; i<score->count; ++i) {
            const speak_step *s=&score->steps[i];
            if (s->sound.phone==PH_X) {
                assert(s->sound.ich == (s->sound.first==0));
                if (s->sound.ich) ++palatal; else ++velar;
            }
            if (s->sound.first==13 && ph_vowel(s->sound.phone)) {
                assert((s->sound.gain>1) == (s->sound.syllable==1));
                if (s->sound.gain>1) ++stressed;
            }
        }
        assert(palatal==2 && velar==1 && stressed==1);
        jv_speak_free(score);
    }
    const char *word="kopfhoererverstaerker";
    char manual[256], speech[256];
    unsigned at=0, first, last;
    assert(jv_next_phonemes(word,NULL,LG_DE,JV_VTRX_OFF,1,&at,&first,&last,manual,sizeof manual)==1);
    at=0;
    assert(jv_next_phonemes(word,NULL,LG_DE,JV_VTRX_OFF,0,&at,&first,&last,speech,sizeof speech)==1);
    assert(!strcmp(speech,manual) && strstr(manual,"/ K ER]"));
    jv_engine *e=jv_create();
    jv_text(e,word,LG_DE);
    jv_note_on(e,0,60,100,0,1);
    assert(!strcmp(sing[1].w,word) && sing[1].wns==6);
    jv_destroy(e);
}

/* Exercise the fallback directly so future dictionary additions cannot mask
 * overlapping spellings or the syllable markers on their onsets. */
static void german_fallback_words(void)
{
    static const struct {
        const char *word;
        uint8_t syllables, count, phones[8];
    } cases[] = {
        {"stsei", 1, 4, {SYB|PH_SH, PH_TS, PH_A, PH_I}},
        {"schaefoe", 2, 4, {SYB|PH_SH, PH_EH, SYB|PH_F, PH_ER}},
        {"aschteu", 2, 5, {SYB|PH_A, PH_SH, SYB|PH_T, PH_O, PH_I}},
        {"rRzZch", 1, 3, {SYB|PH_RR, PH_Z, PH_X}},
    };
    uint8_t phones[SW_MAX];
    uint32_t syllables;
    for (unsigned i = 0; i < NELEM(cases); ++i) {
        const char *word = cases[i].word;
        assert(sy_rule_word(LG_DE, word, (unsigned)strlen(word), phones, &syllables) == cases[i].count);
        assert(syllables == cases[i].syllables);
        assert(!memcmp(phones, cases[i].phones, cases[i].count));
    }
}

static void german_cardinals(void)
{
    const char *units[]={"ein","zwei","drei","vier","fuenf","sechs","sieben","acht","neun"};
    const char *tens[]={"zwanzig","dreissig","vierzig","fuenfzig","sechzig","siebzig","achtzig","neunzig"};
    jv_engine *e=jv_create();
    assert(e);
    for (unsigned t=0;t<NELEM(tens);++t) {
        for (unsigned u=0;u<=NELEM(units);++u) {
            char word[32];
            if (u) snprintf(word,sizeof word,"%sund%s",units[u-1],tens[t]);
            else snprintf(word,sizeof word,"%s",tens[t]);
            uint8_t phones[SW_MAX];
            unsigned len=(unsigned)strlen(word), syllables;
            uint16_t entry=lex_lookup(LG_DE,word,len);
            assert(entry && len<sizeof sing[0].w);
            unsigned n=sy_word(LG_DE,word,len,phones,&syllables);
            assert(n>=3 && syllables==(u==7 ? 5u : u ? 4u : 2u));
            assert(phones[n-2]==PH_IH && phones[n-1]==PH_X);
            uint32_t ich=sy_ich_mask(LG_DE,word,phones,n,entry,JV_VTRX_OFF);
            assert(ich & (UINT32_C(1)<<(n-1)));
            if (!strcmp(tens[t],"achtzig")) assert(!(ich & (UINT32_C(1)<<(n-4)))); /* ach */
        }
    }
    const uint8_t expected[]={SYB|PH_D,PH_RT,PH_A,PH_I,SYB|PH_TS,PH_E,PH_N};
    for (int model=0;model<JV_VTRX_COUNT;++model) {
        jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(model));
        uint8_t phones[SW_MAX]; unsigned syllables;
        assert(sy_word(LG_DE,"dreizehn",8,phones,&syllables)==sizeof expected);
        assert(syllables==2 && !memcmp(phones,expected,sizeof expected));
        jv_speak_score *score=jv_speak_prepare("dreizehn ja",LG_DE,NULL,NULL,model);
        assert(score);
        unsigned pos=0;
        for (unsigned i=0;i<score->count;++i) {
            const speak_step *step=&score->steps[i];
            if (step->sound.first || step->sound.pause || step->sound.stage) continue;
            assert(pos<sizeof expected && step->sound.phone==(expected[pos++]&63));
            if (step->sound.phone==PH_E) assert(step->us==vt06_duration_us[ST_DE_E_LONG]);
        }
        assert(pos==sizeof expected);
        jv_speak_free(score);
    }
    jv_destroy(e);
}

static void vs6_count_dictionary(void)
{
    for (int profile=JV_VTRX_OFF; profile<JV_VTRX_COUNT; ++profile) {
        jv_engine *e=jv_create();
        assert(e);
        jv_text(e,"EINS",LG_DE);
        jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(profile));
        jv_note_on(e,0,55,105,0,1);
        float out[JV_BLOCK];
        jv_render(e,out);
        int vs6=profile==JV_VTRX_VT06 || profile==JV_VTRX_VT06HF;
        assert(sing[1].np==4 && sing[1].ph[1]==(vs6 ? PH_IH : PH_I));
        assert(sing[1].ph[2]==PH_N && sing[1].ph[3]==PH_S);
        uint8_t phones[SW_MAX];
        uint32_t syllables;
        assert(jv_word_base(LG_DE,"eins",4,phones,&syllables)==4 && syllables==1);
        assert(phones[1]==(vs6 ? PH_IH : PH_I));
        const char *seven[] = {"sieben", "zieben"};
        for (int i = 0; i < 2; ++i) {
            unsigned initial = i ? PH_TS : PH_Z;
            assert(sy_word(LG_DE,seven[i],6,phones,&syllables)==5 && syllables==2);
            assert(phones[0]==(SYB | (vs6 ? PH_S : initial)));
            assert(jv_word_base(LG_DE,seven[i],6,phones,&syllables)==5 && syllables==2);
            assert(phones[0]==(SYB | (vs6 ? PH_S : initial)));
        }
        jv_destroy(e);
    }
}

static void vt06_german_transitions(void)
{
    /* Manual MIDI articulation uses the same lexical entry as SPEAK. */
    jv_engine *engine=jv_create();
    assert(engine);
    uint8_t seven[SW_MAX];
    uint32_t syllables;
    assert(sy_word(LG_DE,"sieben",6,seven,&syllables) && syllables == 2);
    assert((seven[0] & ~SYB) == PH_Z);
    jv_text(engine,"sechs secks",LG_DE);
    const uint8_t phones[]={PH_Z,PH_EH,PH_K,PH_S};
    for(int id=1;id<=2;++id){
        jv_note_on(engine,0,43,102,0,id);
        assert(sing[0].np==sizeof phones && !memcmp(sing[0].ph,phones,sizeof phones));
        jv_note_off(engine,0,43,id);
    }
    jv_destroy(engine);
    static jv_speak_plan correct, alternate;
    test_score(&correct,"sechs",NULL,LG_DE,1.75);
    test_score(&alternate,"secks",NULL,LG_DE,1.75);
    assert(correct.count==alternate.count);
    assert(correct.events[0].phone==PH_Z && correct.events[1].phone==PH_EH);
    unsigned closures=0;
    for(unsigned i=0;i<correct.count;++i) {
        const jv_speak_event *ev=&correct.events[i];
        assert(ev->phone==alternate.events[i].phone && ev->end==alternate.events[i].end);
        assert(ev->phone!=PH_X);
        if(ev->phone==PH_K) {
            closures+=ev->stage==0;
        }
    }
    assert(closures==1);
    test_score(&correct,"eins zwei",NULL,LG_DE,1.75);
    test_score(&alternate,"eins |1 zwei",NULL,LG_DE,1.75);
    unsigned short_closure=0, normal_closure=0;
    for(unsigned i=1;i<correct.count;++i)
        if(correct.events[i].phone==PH_TS && !correct.events[i].stage)
            short_closure=correct.events[i].end-correct.events[i-1].end;
    for(unsigned i=1;i<alternate.count;++i)
        if(alternate.events[i].phone==PH_TS && !alternate.events[i].stage)
            normal_closure=alternate.events[i].end-alternate.events[i-1].end;
    assert(short_closure>0 && normal_closure>short_closure);
}

static void speak_prosody(void)
{
    jv_speak_plan plan;
    const char *endings[]={"we agree.","we agree,","we agree?"};
    float previous=-10;
    for (unsigned i=0;i<NELEM(endings);++i) {
        test_score(&plan,endings[i],NULL,LG_EN,1);
        assert(plan.count && plan.events[plan.count-1].pitch>previous);
        previous=plan.events[plan.count-1].pitch;
    }
    test_score(&plan,"a",NULL,LG_EN,1);
    unsigned vowel=plan.events[plan.count-1].end;
    test_score(&plan,"strap",NULL,LG_EN,1);
    unsigned onset=0;
    for (unsigned i=0;i<plan.count && !ph_vowel(plan.events[i].phone);++i)
        onset=plan.events[i].end;
    assert(onset>.1*plan.events[plan.count-1].end && plan.events[plan.count-1].end>vowel);
    test_score(&plan,"strap",NULL,LG_EN,.1);
    for (unsigned i=1;i<plan.count;++i) assert(plan.events[i].end>plan.events[i-1].end);

    jv_speak_score *score=jv_speak_prepare("we agree?",LG_EN,NULL,NULL,JV_VTRX_SV02);
    jv_engine *e=jv_create();
    assert(score && e);
    unsigned duration=0;
    for (int human=0;human<2;++human) {
        assert(jv_speak_play(e,score,human,1,0,48+12*human,100,1));
        unsigned end=e->speak.events[e->speak.count-1].end;
        if (human) assert(end==duration);
        duration=end;
        float out[CTL],lo=0,hi=0;
        for (unsigned j=0;j<end;++j) {
            jv_render(e,out);
            lo=fminf(lo,e->speak_pitch); hi=fmaxf(hi,e->speak_pitch);
        }
        assert(human ? hi-lo>1 : hi==0 && lo==0);
    }
    jv_speak_free(score);
    jv_destroy(e);
}

/* Use the same prepared score and playback API as the plugin. */
static void sechs_articulation(void)
{
    const uint8_t phones[]={PH_Z,PH_EH,PH_K,PH_S};
    for (int model=0;model<JV_VTRX_COUNT;++model) {
        if (!jv_voice_available(model)) continue;
        jv_engine *e=jv_create();
        assert(e);
        jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(model));
        jv_text(e,"sechs",LG_DE);
        jv_note_on(e,0,48,100,0,1);
        const sing_t midi=sing[1];
        assert(midi.np==sizeof phones && !memcmp(midi.ph,phones,sizeof phones));
        jv_speak_score *score=jv_speak_prepare("sechs",LG_DE,NULL,NULL,model);
        assert(score);
        for (int human=0;human<2;++human) {
            assert(jv_speak_play(e,score,human,1.,0,48,100,2));
            unsigned heard=0, stages=0;
            do {
                float audio[CTL];
                jv_render(e,audio);
                const sing_t *voice=&sing[1];
                assert(voice->np==midi.np && !memcmp(voice->ph,midi.ph,midi.np));
                assert(voice->nu==midi.nu && voice->cd==midi.cd && !voice->jv_consonant_unit);
                assert(voice->cdon==(voice->i>=midi.cd));
                if (voice->i==heard) ++heard;
                assert(voice->i+1u==heard);
                if (sing_phon(voice)==PH_K) {
                    stages|=1u<<voice->st;
                    if (jv_is_vs6(model)) assert(e->votrax[1][0].vs6.noise_phone==PH_K);
                }
            } while (!jv_speak_at_line_end(e));
            assert(heard==sizeof phones && stages==7);
        }
        jv_speak_free(score);
        jv_destroy(e);
    }
}

static void speak_zwanzig(void)
{
    for (int model=JV_VTRX_VT06; model<=JV_VTRX_VT06HF; ++model) {
        jv_speak_score *score=jv_speak_prepare("zwanzig",LG_DE,NULL,NULL,model);
        jv_engine *e=jv_create();
        assert(score && e);
        jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(model));
        for (int human=0;human<2;++human) {
            assert(jv_speak_play(e,score,human,1,0,48,100,1));
            int heard_ich=0;
            for (unsigned i=0;i<e->speak.count;++i) {
                const jv_speak_event *ev=&e->speak.events[i];
                assert(ev->phone!=PH_G);
                if (ev->phone==PH_X) {
                    assert(ev->ich && i && e->speak.events[i-1].phone==PH_IH);
                    heard_ich=1;
                }
            }
            assert(heard_ich);
        }
        jv_destroy(e);
        jv_speak_free(score);
    }
}

static void speak_duration_prefixes(void)
{
    jv_speak_plan plan;
    const char *words[]={"sieben","/50sieben","\\50sieben","/200sieben","/5000000000000000000sieben"};
    const double scale[]={1,.5,.5,2,50};
    unsigned base=0;
    for (unsigned i=0;i<NELEM(words);++i) {
        test_score(&plan,words[i],NULL,LG_DE,1);
        unsigned end=plan.events[plan.count-1].end;
        if (!i) base=end;
        assert(fabs(end/scale[i]-base)<=2);
    }
    const char line[]="/50a |200 b";
    const uint16_t local[sizeof line]={[3]=200};
    test_score(&plan,line,local,LG_RU,.5);
    unsigned vowel=plan.events[0].end, gap=plan.events[1].end-vowel;
    assert(plan.events[1].pause && fabs(gap*1000.*CTL/FS-200)<2);
    test_score(&plan,"a |200 b",NULL,LG_RU,1);
    assert(plan.events[0].end==vowel);
}

static void speak_revoice_keeps_articulation(void)
{
    jv_engine *e=jv_create();assert(e);
    jv_control(e,JV_CTRL_VTRX,1./3);
    assert(jv_speak_start(e,"aaaa |200 eeee",LG_EN,NULL,NULL,1,0,48,100,1));
    float out[JV_BLOCK];
    for(int b=0;b<12;++b)jv_render(e,out);
    assert(e->speak_voice[1]==2);
    const uint32_t tick=e->speak.block, index=e->speak.index;
    const int phone=sing_phon(&sing[1]), envelope=e->envelope[1];
    const uint32_t phase=trk[1].voice.history.phase;
    const uint8_t chord[]={48,55,60};
    jv_speak_revoice(e,chord,3,1);
    assert(jv_active(e)==3 && e->speak.block==tick && e->speak.index==index);
    for(int k=1;k<=3;++k) {
        assert(trk[k].voice.note==chord[k-1] && trk[k].voice.history.phase==phase);
        assert(sing_phon(&sing[k])==phone && e->envelope[k]==envelope);
    }
    jv_control(e,JV_CTRL_VTRX,2./3);
    assert(e->speak.block==tick && e->speak.index==index && e->declick_pending);
    for(int k=1;k<=3;++k)assert(e->speak_voice[k]==JV_VTRX_SV01+1 && trk[k].voice.history.phase==phase);
    jv_render(e,out); /* finish the outgoing VT06 block before draining its EQ */
    assert(e->rendered[1].eq_faded && sing_phon(&sing[1])==phone);
    jv_render(e,out);
    for(int k=1;k<=3;++k){
        assert(sing_phon(&sing[k])==phone);
        if (jv_voice_available(JV_VTRX_SV01)) assert(e->votrax[k][0].profile==JV_VTRX_SV01);
    }
    for(int i=0;i<JV_BLOCK;++i)assert(isfinite(out[i]));
    jv_speak_revoice(e,NULL,0,1);
    for(int b=0;b<40;++b)jv_render(e,out);
    assert(e->speak.block==tick+42);
    for(int i=0;i<JV_BLOCK;++i)assert(out[i]==0);
    const uint8_t next[]={57};
    jv_speak_revoice(e,next,1,1);
    assert(!e->split_muted[1] && trk[1].voice.note==57);
    jv_speak_stop(e);
    for(int b=0;b<50;++b)jv_render(e,out);
    assert(!jv_active(e));
    jv_destroy(e);
}

static void osc_gain_routes(void)
{
    for(int profile=0;profile<JV_VTRX_COUNT;++profile) {
        if (!jv_voice_available(profile)) continue;
        for(int pure_noise=0;pure_noise<2;++pure_noise) {
            double energy[2]={0,0};
            for(int setting=0;setting<2;++setting) {
                jv_engine *e=jv_create();assert(e);
                jv_seed(e,1234);
                jv_mod_config config;jv_mod_defaults(&config);
                config.osc_gain_db=setting ? 12 : -12;
                jv_mod_configure(e,&config);
                jv_control(e,JV_CTRL_BREATH,pure_noise);
                jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(profile));
                jv_text(e,"aa",LG_EN);
                jv_note_on(e,0,60,100,0,1);
                for(int block=0;block<100;++block) {
                    float out[JV_BLOCK];jv_render(e,out);
                    for(int i=0;i<JV_BLOCK;++i) {
                        assert(isfinite(out[i]));
                        if(block>=50)energy[setting]+=out[i]*out[i];
                    }
                }
                jv_destroy(e);
            }
            assert(energy[0]>0);
            if(pure_noise)assert(energy[0]==energy[1]);
            else assert(energy[1]>4*energy[0]);
        }
    }
}

static void speak_automated_repeats(void)
{
    jv_engine *e=jv_create();
    const int models[]={JV_VTRX_VT06,JV_VTRX_SV01,JV_VTRX_SV02};
    const char *words[]={"[EH:4141]","[EH3:4141]","[E2:4141]"};
    float audio[CTL];
    for (unsigned m=0;m<NELEM(models);++m) {
        if (!jv_voice_available(models[m])) continue;
        char text[64]={0};
        jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(models[m]));
        assert(jv_pack_phonemes(words[m],strlen(words[m]),models[m],text,sizeof text-1)>0);
        assert(jv_speak_start(e,text,LG_EN,NULL,NULL,1,0,60,100,1));
        unsigned writes=0;
        for (unsigned t=0;t<2000 && !jv_speak_at_line_end(e);++t) {
            jv_control(e,JV_CTRL_SPEECH_RATE,t%2);
            jv_render(e,audio);
            unsigned index=sing[1].repeat_index;
            if (models[m]==JV_VTRX_SV02)
                index=1+(e->sv02[1][0].command.id & 63);
            else
                assert(sing[1].repeat_onset==(index!=writes));
            if (index!=writes) {
                assert(index==writes+1);
                writes=index;
            }
        }
        assert(writes==4 && jv_speak_at_line_end(e));
    }
    assert(jv_speak_start(e,"|200 a",LG_EN,NULL,NULL,1,0,60,100,1));
    unsigned pause=(unsigned)lround(.2*FS/CTL);
    for (unsigned t=0;t<=pause;++t) {
        jv_control(e,JV_CTRL_SPEECH_RATE,t%2);
        jv_render(e,audio);
        assert(e->speak_pause[1]==(t<pause));
    }
    jv_destroy(e);
}

static void timed_model_repeats(void)
{
    const int models[]={JV_VTRX_SV01,JV_VTRX_VT06,JV_VTRX_VT06HF};
    float audio[CTL];
    for (unsigned m=0;m<NELEM(models);++m) {
        if (!jv_voice_available(models[m])) continue;
        int model=models[m],sc01=model==JV_VTRX_SV01;
        for (int mode=0;mode<3;++mode) { /* keyboard, NEWSPEAK, SPEAK */
            jv_engine *e=jv_create();
            assert(e);
            jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(model));
            jv_control(e,JV_CTRL_NEWSPEAK,mode==1 ? 1 : 0);
            const char *input=sc01 ? "[eh3:41 / OO1]" : "[eh:41 / O]";
            char packed[128]={0};
            assert(jv_pack_phonemes(input,(unsigned)strlen(input),model,packed,sizeof packed-1)>0);
            if (mode==2) assert(jv_speak_start(e,packed,LG_EN,NULL,NULL,1,0,60,100,1));
            else {
                jv_text(e,packed,LG_EN);
                jv_note_on(e,0,60,100,0,1);
            }
            unsigned changes=0,total=0,second=0;
            for (unsigned t=0;t<400;++t) {
                jv_render(e,audio);
                sing_t *s=&sing[1];
                if (!s->repeat_index) break;
                if (!t) total=s->native_blocks;
                if (s->repeat_index!=changes) {
                    assert(s->repeat_index==changes+1 && changes<2);
                    ++changes;
                    if (changes==2) second=t;
                    if (sc01) {
                        sc01_chip *chip=&e->votrax[1][0].sc01.chip;
                        assert(chip->command.code==0 && chip->command.repeat_index==changes);
                        assert(chip->command.samples==s->repeat_blocks*CTL && chip->ticks<2);
                    } else assert(e->votrax[1][0].vs6.elapsed==1);
                }
                if (mode!=2 && t>total+4) break; /* held vowel stays on its last write */
            }
            assert(changes==2 && total>10 && abs((int)(5*second)-(int)(4*total))<=10);
            jv_destroy(e);
        }
        if (!sc01) {
            jv_engine *e=jv_create();
            jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(model));
            char packed[64]={0};
            assert(jv_pack_phonemes("[T:44]",6,model,packed,sizeof packed-1)>0);
            assert(jv_speak_start(e,packed,LG_EN,NULL,NULL,1,0,60,100,1));
            unsigned stages[2]={0};
            while (e->speak.count) {
                jv_render(e,audio);
                if (!e->speak.count) break;
                sing_t *s=&sing[1];
                assert(s->repeat_index>=1 && s->repeat_index<=2);
                stages[s->repeat_index-1]|=1u<<s->st;
            }
            assert(stages[0]==7 && stages[1]==7);
            jv_destroy(e);
        }
    }
}

static void editable_native_phones(void)
{
    jv_engine *e=jv_create();
    assert(e);
    for (int model=JV_VTRX_SV01;model<=JV_VTRX_SV02;++model) {
        int sv02=model==JV_VTRX_SV02;
        char packed[128]={0};
        const char *input=sv02 ? "[E2:14 / LB:3]" : "[EH3 / OO1]";
        int length=jv_pack_phonemes(input,(unsigned)strlen(input),model,packed,sizeof packed-1);
        assert(length>0);
        if (!jv_voice_available(model)) continue;
        jv_reset(e);
        jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(model));
        jv_text(e,packed,LG_RU);
        float audio[CTL];
        for (int i=0;i<2;++i) {
            jv_note_on(e,0,50+i,100,0,10+i);
            jv_render(e,audio);
            int k=1;
            while(k<=JV_MAX_VOICES && e->ids[k]!=10+i)++k;
            assert(k<=JV_MAX_VOICES);
            if(sv02)assert(e->sv02[k][0].command.code==(i ? SC02_LB : SC02_E2));
            else assert(e->votrax[k][0].sc01.chip.command.code==(i ? 22 : 0));
        }
        assert(jv_speak_start(e,packed,LG_RU,NULL,NULL,1,0,60,100,99));
        int seen=0;
        for(unsigned step=0;e->speak.count && step<3000;++step) {
            jv_render(e,audio);
            for(int k=1;k<=JV_MAX_VOICES;++k)if(e->speak_voice[k]) {
                unsigned code=sv02 ? e->sv02[k][0].command.code : e->votrax[k][0].sc01.chip.command.code;
                if(code==(sv02 ? SC02_E2 : 0))seen|=1;
                if(code==(sv02 ? SC02_LB : 22))seen|=2;
            }
        }
        assert(seen==3);
    }
    jv_destroy(e);
}

static void inline_lyric_routes(void)
{
    jv_engine *e=jv_create();assert(e);
    jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(JV_VTRX_VT06));
    jv_control(e,JV_CTRL_VOICES,9./63);
    const char *line="a #sV02 #eXt a #VT06HF a #INT a #SV01 a #VOICE #EXT a";
    const int models[]={JV_VTRX_VT06,JV_VTRX_SV02,JV_VTRX_VT06HF,JV_VTRX_VT06HF,JV_VTRX_SV01,JV_VTRX_OFF,JV_VTRX_VT06};
    const int sources[]={0,1,1,0,0,1,0};
    float left[CTL],right[CTL];
    jv_text(e,line,LG_RU);
    for(unsigned i=0;i<NELEM(models);++i) {
        jv_note_on(e,0,50+i,100,0,1+i);
        jv_render_stereo(e,left,right);
        // Each note owns its word, including when the cursor wraps to the first word.
        for(unsigned j=0;j<=i;++j) {
            int slot=0;
            for(int k=1;k<=JV_MAX_VOICES;++k)
                if(trk[k].voice.active && e->ids[k]==(int)j+1)slot=k;
            assert(slot && !strcmp(sing[slot].w,"a"));
            assert(e->rendered[slot].model==1+models[j] && e->rendered[slot].external==sources[j]);
        }
    }
    jv_panic(e);
    assert(jv_speak_start(e,line,LG_RU,NULL,NULL,1,0,55,100,10));
    unsigned word=0,previous=0;
    for(unsigned i=0;i<e->speak.count;++i) {
        const jv_speak_event *event=&e->speak.events[i];
        if(event->pause)continue;
        if(event->first!=previous){++word;previous=event->first;}
        assert(word<6 && event->last==event->first+1 && line[event->first]=='a');
        assert(jv_route_model(event->route,JV_VTRX_VT06)==models[word]);
        assert(jv_route_external(event->route,0)==sources[word]);
    }
    assert(word==5);
    while(e->speak.count) {
        jv_render_stereo(e,left,right);
        if(!e->speak.count)break;
        jv_lyric_route event=e->speak.events[e->speak.index].route;
        assert(e->rendered[1].model==1+jv_route_model(event,JV_VTRX_VT06));
        assert(e->rendered[1].external==jv_route_external(event,0));
    }
    assert(jv_vtrx_index(e->controls[JV_CTRL_VTRX])==JV_VTRX_VT06 && e->controls[JV_CTRL_EXT_INPUT]==0);
    assert(jv_speak_start(e,"a",LG_RU,NULL,NULL,1,0,55,100,11));
    jv_render_stereo(e,left,right);
    assert(!e->speak.events[0].route.model && !e->speak.events[0].route.source);
    assert(!jv_speak_start(e,"#EXT #SV02",LG_RU,NULL,NULL,1,0,55,100,12));
    assert(jv_speak_start(e,"#VT06HF #EXT a\r\na",LG_RU,NULL,NULL,1,0,55,100,13));
    jv_lyric_route last=e->speak.events[e->speak.count-1].route;
    assert(!last.model && !last.source);

    // The old word's coda still goes through SV01 before the VT06HF vowel starts.
    jv_reset(e);jv_text(e,"#SV01 eins #VT06HF #EXT a",LG_DE);
    jv_note_on(e,0,60,100,0,1);
    for(int b=0;b<80;++b)jv_render_stereo(e,left,right);
    int pitch=60,id=1;
    assert(jv_legato_note(e,0,&pitch,&id,0,64,2,100,0));
    assert(sing[1].fast && sing[1].route.model==1+JV_VTRX_VT06HF);
    assert(sy_sounding_route(&sing[1]).model==1+JV_VTRX_SV01);
    for(int b=0;b<500 && sing[1].i<sing[1].fast;++b)jv_render_stereo(e,left,right);
    jv_render_stereo(e,left,right);
    assert(e->rendered[1].model==1+JV_VTRX_VT06HF && e->rendered[1].external);
    jv_text(e,"a",LG_DE);jv_follow_new_line(e);
    jv_render_stereo(e,left,right);
    assert(!sing[1].route.model && !sing[1].route.source);
    assert(e->rendered[1].model==1+JV_VTRX_OFF && !e->rendered[1].external);
    jv_destroy(e);
}

static void inline_external_carrier(void)
{
    jv_engine *a=jv_create(),*b=jv_create();assert(a && b);
    for(int external=0;external<=1;++external) {
        jv_engine *engines[]={a,b};
        for(int j=0;j<2;++j) {
            jv_engine *e=engines[j];
            jv_reset(e);jv_seed(e,1234);
            jv_control(e,JV_CTRL_EXT_INPUT,!external); // Both tags override the opposite panel setting.
            jv_control(e,JV_CTRL_BREATH,0);jv_control(e,JV_CTRL_IMAGE,0);
            jv_text(e,external ? "#VT06HF #EXT a" : "#VT06HF #INT a",LG_RU);
            jv_note_on(e,0,55,100,0,1);
        }
        double difference=0,energy=0;
        for(int block=0;block<160;++block) {
            float input[CTL],al[CTL],ar[CTL],bl[CTL],br[CTL];
            for(int i=0;i<CTL;++i)input[i]=.3f*sinf((block*CTL+i)*.043f);
            jv_render_input(a,input,NULL,al,ar);
            jv_render_input(b,NULL,NULL,bl,br);
            for(int i=0;i<CTL;++i) {
                difference+=fabs(al[i]-bl[i]);
                energy+=fabs(al[i]);
                assert(ar[i]==br[i]); // Only the left sidechain channel was driven.
            }
        }
        assert(energy>.001);
        assert(external ? difference>.001 : difference==0);
    }
    jv_destroy(a);jv_destroy(b);
}

static void optional_dictionaries(int partial)
{
    jv_engine *engine = jv_create();
    assert(engine);
    const dict_data *bank = jv_dictionaries();
    assert(!bank->fr_count && !bank->ru_count && !bank->cmu_count && bank->lex_count == (partial ? 2u : 1u));
    assert(bank->de_count == (partial ? 1u : 0u));
    const char *words[] = {"camera", "dreizehn", "chto"};
    const unsigned languages[] = {LG_EN, LG_DE, LG_RU};
    for (int model = 0; model < JV_VTRX_COUNT; ++model) {
        for (unsigned i = 0; i < NELEM(words); ++i) {
            unsigned len = (unsigned)strlen(words[i]), ns, expected_ns;
            uint8_t actual[SW_MAX], expected[SW_MAX];
            unsigned n = sy_resolve_word(languages[i], words[i], len, model, actual, &ns);
            if (partial && languages[i] == LG_DE) {
                assert(n == 1 && ns == 1 && actual[0] == (SYB | PH_U));
            } else {
                assert(n && n == sy_rule_word(languages[i], words[i], len, expected, &expected_ns));
                assert(ns == expected_ns && !memcmp(actual, expected, n));
            }
            jv_speak_score *score = jv_speak_prepare(words[i], languages[i], NULL, NULL, model);
            assert(score && score->count && score->steps[0].sound.phone == (actual[0] & ~SYB));
            jv_speak_free(score);
        }
    }
    jv_destroy(engine);
}

static void mixed_unison_models(void)
{
    jv_engine *e=jv_create();
    assert(e);
    float block[JV_BLOCK];
    const unsigned char chord[]={50,53,57,64};
    const int expected[]={JV_VTRX_VT06,JV_VTRX_SV01,JV_VTRX_SV02,JV_VTRX_OFF,JV_VTRX_VT06};
    for(int mode=0;mode<5;++mode){
        jv_reset(e);
        jv_control(e,JV_CTRL_UNISON,1);
        jv_control(e,JV_CTRL_UNISON_MODELS,1);
        jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(JV_VTRX_VT06));
        jv_control(e,JV_CTRL_VOICES,1);
        if(mode<2){
            jv_control(e,JV_CTRL_NEWSPEAK,mode);
            jv_text(e,"a a a a",LG_DE);
            for(int note=0;note<4;++note)jv_note_on(e,0,chord[note],100,0,note);
        }else if(mode<4){
            jv_control(e,JV_CTRL_NEWSPEAK,mode==2 ? 1./3:2./3);
            assert(jv_speak_start(e,"a",LG_DE,NULL,NULL,1,0,chord[0],100,1));
            jv_speak_revoice(e,chord,4,16);
        }else{
            jv_text(e,"a",LG_DE);
            jv_split_note_on(e,chord[0],100,0,1,64,0);
            jv_split_revoice(e,1,chord,4,16);
        }
        jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(JV_VTRX_VT06HF));
        for(int b=0;b<10;++b)jv_render(e,block);
        for(int note=0;note<4;++note){
            unsigned layers=0;
            for(int k=1;k<=JV_MAX_VOICES;++k)
                if(trk[k].voice.active && trk[k].voice.note==chord[note] && !e->split_muted[k]){
                    int layer=e->unison_model[k].layer;
                    assert(layer<16 && !(layers&(1u<<layer)));
                    assert(fabs(e->mod_offset[k]-layer/16.)<1e-6);
                    assert(fabs(e->detune_position[k]-(2.*layer/15.-1.))<1e-6);
                    layers|=1u<<layer;
                    assert(e->rendered[k].model==expected[layer/4]+1);
                }
            assert(layers==0xffffu);
        }
        if(mode==4){
            jv_split_revoice(e,1,chord+2,2,32);
            for(int note=2;note<4;++note){
                int sounding=0;
                for(int k=1;k<=JV_MAX_VOICES;++k)
                    if(e->key_down[k] && !e->split_muted[k] && trk[k].voice.note==chord[note])++sounding;
                assert(sounding==32);
            }
        }
    }
    assert(jv_unison_layer_model(JV_VTRX_VT06,16)==expected[4]);
    assert(jv_unison_layer_model(JV_VTRX_VT06HF,0)==JV_VTRX_VT06HF);
    assert(jv_unison_layer_model(JV_VTRX_VT06HF,4)==JV_VTRX_SV01);
    assert(jv_unison_layer_model(JV_VTRX_VT06HF,16)==JV_VTRX_VT06);
    jv_destroy(e);
}

/* Empty MIDI lines generate a repeatable phrase. Exercise both the phrase
 * vocabulary and the syllable cursor through the public note API. */
static void empty_line_phrases(void)
{
    static const struct {
        int language;
        const char *words[4];
    } cases[] = {
        {LG_ES, {"pero", "pero", "mi", "rio"}},
        {LG_EN, {"we", "go", "this", "border"}},
        {LG_JA, {"shiroi", "shiroi", "shiroi", "kaigan"}},
        {LG_DE, {"lied", "welle", "welle", "licht"}}
    };
    jv_engine *e = jv_create();
    assert(e);
    for (unsigned i = 0; i < NELEM(cases); ++i) {
        jv_reset(e);
        jv_text(e, "", cases[i].language);
        for (int note = 0; note < 4; ++note) {
            jv_note_on(e, 0, 48 + note, 100, 0, note);
            assert(strcmp(sing[0].w, cases[i].words[note]) == 0);
            jv_note_off(e, 0, 48 + note, note);
        }
    }
    jv_destroy(e);
}

int main(int argc, char **argv) {
    jv_find_voice_data();
    if (argc == 2) {
        int partial = !strcmp(argv[1], "--partial");
        assert(partial || !strcmp(argv[1], "--rules"));
        optional_dictionaries(partial);
        return 0;
    }
    assert(jv_dictionaries()->cmu_count == 1595);
    voice_source_reference();
    formant_tuning_reference();
    formant_transition_reference();
    phoneme_clock_release();
    syllable_and_timing_reference();
    note_syllable_carry();
    repeated_dash_holds_coda();
    inline_lyric_routes();
    inline_external_carrier();
    if (jv_voice_available(JV_VTRX_SV02)) sc02_counter_clock_spectrum();
    timed_model_repeats();
    speak_automated_repeats();
    editable_native_phones();
    {
        jv_engine *e=jv_create();
        jv_text(e,"eins zwei",LG_DE);
        jv_note_on(e,0,60,100,0,1);
        float out[JV_BLOCK];
        for(int i=0;i<80;++i)jv_render(e,out);
        uint32_t phase=trk[1].voice.history.phase;
        int env=e->envelope[1],pitch=60,id=1;
        assert(jv_legato_note(e,0,&pitch,&id,0,64,2,100,0));
        assert(jv_position(e)==2 && jv_active(e)==1 && trk[1].voice.note==64);
        assert(phase==trk[1].voice.history.phase && env==e->envelope[1] && env>0);
        assert(sing[1].fast>0); /* The unsung coda of eins survived the join. */
        jv_note_off(e,0,60,1);assert(trk[1].voice.gate);
        jv_note_off(e,0,64,2);assert(!trk[1].voice.gate);
        jv_destroy(e);
    }
    speak_timing_tables();
    speak_prosody();

    for(int profile=0;profile<JV_VTRX_COUNT;++profile) if (jv_voice_available(profile)) tract_ringout(profile);
    if (jv_voice_available(JV_VTRX_SV02)) manual_stop_release();
    if (jv_voice_available(JV_VTRX_SV02)) sv02_zwei_onset();
    if (jv_voice_available(JV_VTRX_SV02)) sv02_camera_vowels();
    manual_rhotic_onset();
    speak_duration_prefixes();
    speak_zwanzig();
    sechs_articulation();
    english_pronunciations();
    vs6_count_dictionary();
    german_fallback_words();
    german_cardinals();
    german_base_dictionary();
    french_fallback_words();
    french_dictionary_playback();
    russian_dictionary();
    russian_chip_tracts();
    for (int profile = JV_VTRX_VT06; profile <= JV_VTRX_VT06HF; ++profile) {
        vt06_f_sch_bands(profile);
        vt06_held_diphthongs(profile);
        vt06_held_vier(profile);
        vt06_kraft_coda(profile);
        vt06_bleed_spectrum(profile);
        vt06_krm_vowels(profile);
        vt06_english_codas(profile);
        vt06_t_release(profile, LG_EN, 51.0 / 127);
        vt06_t_release(profile, LG_DE, 51.0 / 127);
        vt06_t_release(profile, LG_EN, 1);
        vt06_compact_t(profile,"tee",0);
        vt06_compact_t(profile,"sterne",0);
        vt06_compact_t(profile,"roboter",2);
        int zwei = vt06_offglide_blocks(profile, "zwei");
        int drei = vt06_offglide_blocks(profile, "drei");
        assert(zwei >= (int)sy_ms(10) && zwei <= (int)sy_ms(20));
        assert(drei >= (int)sy_ms(10) && drei <= (int)sy_ms(20));
        assert(vt06_offglide_blocks(profile, "eins") > (int)sy_ms(20));
    }
    vt06_fuenf_frication(JV_VTRX_VT06);
    vt06_fuenf_frication(JV_VTRX_VT06HF);
    vt06_german_transitions();
    speak_revoice_keeps_articulation();
    osc_gain_routes();
    {jv_engine* e=jv_create();assert(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_SUB,1);jv_text(e,"aaaa eeee",LG_EN);
     jv_split_note_on(e,48,100,0,700,4,1);jv_split_note_on(e,55,100,1,700,4,1);
     assert(jv_active(e)==8);int sub=0;for(int k=1;k<=64;++k)if(trk[k].voice.active && e->octave_offset[k]==-12)++sub;assert(sub==4);
     jv_split_note_on(e,50,100,0,701,4,1);jv_split_note_on(e,57,100,1,701,4,1);assert(jv_active(e)==8);
     jv_note_off(e,0,50,701);jv_note_off(e,0,57,701);
     float out[JV_BLOCK];for(int i=0;i<1000;++i)jv_render(e,out);assert(jv_active(e)==0);jv_destroy(e);}
    {jv_engine* e=jv_create();assert(e);jv_text(e,"aaaa",LG_EN);
     jv_split_note_on(e,48,100,0,901,1,0);
     float out[JV_BLOCK];for(int i=0;i<15;++i)jv_render(e,out);
     unsigned pos=jv_position(e),phase=sing[1].i,env=e->envelope[1];
     unsigned char notes[]={52,55};jv_split_revoice(e,901,notes,2,1);
     assert(jv_active(e)==2 && jv_position(e)==pos && sing[1].i==phase && e->envelope[1]==env);
     assert(trk[1].voice.note==52 && trk[2].voice.note==55);
     jv_split_revoice(e,901,notes,0,1);
     assert(e->split_muted[1] && e->split_muted[2] && trk[1].voice.gate);
     unsigned char next[]={57};jv_split_revoice(e,901,next,1,1);
     assert(!e->split_muted[1] && e->split_muted[2] && trk[1].voice.note==57);
     assert(jv_position(e)==pos && sing[1].i==phase && e->envelope[1]==env);
     jv_split_release(e,901);for(int i=0;i<1000;++i)jv_render(e,out);
     assert(jv_active(e)==0 && jv_held_notes(e)==0);jv_destroy(e);}
    {jv_engine* e=jv_create();assert(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_SUB,1);jv_text(e,"aaaa",LG_EN);
     jv_split_note_on(e,48,100,0,902,4,0);jv_split_note_on(e,52,100,1,902,4,0);
     unsigned char one[]={48};jv_split_revoice(e,902,one,1,8);
     int audible=0,subs=0;for(int k=1;k<=64;++k)if(trk[k].voice.active && e->key_down[k] && !e->split_muted[k]){++audible;subs+=e->octave_offset[k]==-12;assert(trk[k].voice.note==48);}
     assert(audible==8 && subs==4);
     unsigned char two[]={48,55};jv_split_revoice(e,902,two,2,4);audible=subs=0;
     for(int k=1;k<=64;++k)if(trk[k].voice.active && e->key_down[k] && !e->split_muted[k]){++audible;subs+=e->octave_offset[k]==-12;assert(trk[k].voice.note==48 || trk[k].voice.note==55);}
     assert(audible==8 && subs==4);jv_split_release(e,902);float out[JV_BLOCK];for(int i=0;i<1000;++i)jv_render(e,out);
     assert(jv_active(e)==0);jv_destroy(e);}
    vt06_t_word_boundary();
    vt06hf_bus_lifecycle();
    empty_line_phrases();
    fifth_formant_response();
    undriven_formant_history();
    reserve_chip_histories();
    unison_steals_from_full_reserve();
    mixed_unison_models();
    if (jv_voice_available(JV_VTRX_SV02)) sc02_native_sibilants();
    for (int speak = 0; speak <= 1; ++speak) {
        vt06_durch_level(JV_VTRX_VT06, speak);
        vt06_durch_level(JV_VTRX_VT06HF, speak);
    }
    vtrx_external_breath();
    if (jv_voice_available(JV_VTRX_SV02)) sc02_nasal_transitions();
    if (jv_voice_available(JV_VTRX_SV01)) sc01_rom_clocks();
    if (jv_voice_available(JV_VTRX_SV01)) sc01_speak_commands();
    if (jv_voice_available(JV_VTRX_SV01)) sc01_port_writes();
    if (jv_voice_available(JV_VTRX_SV01)) sc01_english_affricates();
    if (jv_voice_available(JV_VTRX_SV01)) sc01_reopen_after_d();
    russian_stop_onsets();
    divide_chord_modulation();
    for (int mode=JV_VTRX_SV01; mode<=JV_VTRX_SV02; ++mode)
        for (int automatic=0; automatic<=1; ++automatic) {
            if (!jv_voice_available(mode)) continue;
            chip_final_stop(mode,automatic,0);
            chip_final_stop(mode,automatic,log10(1200.)/4);
        }
    if (jv_voice_available(JV_VTRX_SV01)) sc01_voiced_transition();
    if (jv_voice_available(JV_VTRX_SV01)) sc01_articulation_controls();
    detached_choir_syllable();
    {jv_engine* e=jv_create();assert(e);jv_control(e,JV_CTRL_MONO,1);jv_text(e,"aaaa eeee",LG_EN);
     jv_note_on(e,0,60,100,0,1);float out[JV_BLOCK];for(int i=0;i<20;++i)jv_render(e,out);
     unsigned pos=jv_position(e);uint32_t phase=trk[1].voice.history.phase;
     jv_note_on(e,1,72,100,0,2);assert(jv_position(e)==pos && trk[1].voice.history.phase==phase);
     jv_note_on(e,1,76,100,0,3);jv_note_off(e,1,76,3);assert(jv_position(e)==pos && trk[1].voice.gate);
     jv_note_off(e,1,72,2);assert(trk[1].voice.gate);jv_note_off(e,0,60,1);
     for(int i=0;i<1000;++i)jv_render(e,out);assert(jv_active(e)==0);jv_destroy(e);}
    {double controls[JV_CONTROL_COUNT]={0};float shape=0,pwm=0;jv_control_values=controls;jv_carrier=NULL;
     jv_carrier_shape=&shape;jv_pwm_smooth=&pwm;jv_pwm_target=0;
     uint32_t phase=0x28000000u,inc=0x01000000u;
     assert(jv_carrier_wave(4321,phase,inc)==4321);
     shape=controls[JV_CTRL_CARRIER]=.5;assert(jv_carrier_wave(4321,phase,inc)==(int32_t)(2*osc_pulse(phase,inc,0x80000000u)*.50118723f));
     shape=controls[JV_CTRL_CARRIER]=1;assert(jv_carrier_wave(4321,phase,inc)==(int32_t)(osc_saw(phase,inc)*.50118723f));
     jv_control_values=NULL;jv_carrier_shape=NULL;jv_pwm_smooth=NULL;}
    // Divide has a dry centre, two octaves at the left, and a fifth at the right.
    {double controls[JV_CONTROL_COUNT]={0};jv_divide_state state={0};float shape=0,pwm=0;
     jv_control_values=controls;jv_carrier_shape=&shape;jv_pwm_smooth=&pwm;jv_divide=&state;jv_carrier=NULL;
     uint32_t phase=0,inc=0x01000000u;
     glottal_pulse pulse = glottal_prepare(64 << 8);
     const float positions[]={.5,.25,0,.75,1,.5};
     const float expected[][3]={{0,0,0},{.82,0,0},{.82,.82,0},{.82,0,.41},{0,0,.82},{0,0,0}};
     for(int p=0;p<6;++p){
       jv_divide_levels target = jv_divide_targets(positions[p]);
       for(int n=0;n<8000;++n){jv_mix_divide(1234,phase,inc,&target,glottal_divide_source,&pulse);phase+=inc;}
       assert(fabsf(state.amount-expected[p][0])<1e-4f);
       assert(fabsf(state.upper-expected[p][1])<1e-4f);
       assert(fabsf(state.fifth-expected[p][2])<1e-4f);
     }
     uint8_t parity = state.parity;
     assert(jv_mix_divide(1234,0,inc,NULL,glottal_divide_source,&pulse)==1234);
     assert(state.phase==0 && state.parity==(parity^1));
     assert(jv_divide_upper_limit(0x38000000u)==1 && jv_divide_upper_limit(0x40000000u)==0);
     jv_control_values=NULL;jv_divide=NULL;jv_carrier_shape=NULL;jv_pwm_smooth=NULL;}
    /* Random (global) is shared by each unison layer; Random (voice) is not. */
    {jv_engine *r=jv_create();assert(r);jv_seed(r,1234);jv_control(r,JV_CTRL_UNISON,1);jv_control(r,JV_CTRL_VOICES,7.0/63);
     jv_text(r,"aaaa",LG_EN);jv_note_on(r,0,60,100,0,1);
     float shared=r->mod_voice[1].random,individual=r->mod_voice[1].random_voice;int varied=0;
     for(int k=2;k<=8;++k){assert(r->mod_voice[k].random==shared);if(r->mod_voice[k].random_voice!=individual)varied=1;}
     assert(varied);jv_panic(r);jv_note_on(r,0,64,100,0,2);
     assert(r->mod_voice[1].random!=shared);jv_destroy(r);}
    // Edge is stable at centre and progressively restores jitter above it.
    {double controls[JV_CONTROL_COUNT]={0};jv_control_values=controls;jv_carrier=NULL;
     assert(jv_edge_tilt(1900)==800 && jv_edge_presence(1000)==600);
     controls[JV_CTRL_BUZZ]=.25;assert(jv_edge_tilt(1900)==1350 && jv_edge_presence(1000)==800);
     assert(jv_edge_hum(64)==64);
     controls[JV_CTRL_BUZZ]=.5;assert(jv_edge_tilt(1900)==1900 && jv_edge_presence(1000)==1000 && jv_edge_hum(0)==0);
     controls[JV_CTRL_BUZZ]=.75;assert(jv_edge_hum(0)==32);
     controls[JV_CTRL_BUZZ]=1;assert(jv_edge_tilt(1900)==1900 && jv_edge_presence(1000)==1000 && jv_edge_hum(0)==64);
     jv_control_values=NULL;
    }
    // Edge zero: -3 dB above the shelf and -6 dB far below it.
    {float low=0;double lowEnergy=0,highEnergy=0,reference=0;
     for(int n=0;n<44100;++n){float a=sinf(6.28318530718f*20*n/44100);
        float y=jv_edge_soft_low(a,&low,1);if(n>22050){lowEnergy+=y*y;reference+=a*a;}}
     low=0;for(int n=0;n<44100;++n){float b=sinf(6.28318530718f*6000*n/44100),y=jv_edge_soft_low(b,&low,1);if(n>22050)highEnergy+=y*y;}
     assert(fabs(sqrt(lowEnergy/reference)-.50119)<.01);
     assert(fabs(sqrt(highEnergy/reference)-.70795)<.02);
     assert(jv_edge_soft_clip(.4f,0)==.4f && jv_edge_soft_clip(-.4f,0)==-.4f);
     float positive=jv_edge_soft_clip(.4f,1),negative=jv_edge_soft_clip(-.4f,1);
     assert(positive>0 && positive<.2f && fabsf(positive+negative)<1e-7f);
     assert(jv_edge_soft_clip(100,1)<=.12501f && jv_edge_soft_clip(-100,1)>=-.12501f);}
    // Presence is a gentle high shelf: little effect at 100 Hz, more at 6 kHz.
    {float state=0;double low=0,high=0,reference=0;
     for(int n=0;n<44100;++n){float input=sinf(6.28318530718f*100*n/44100),output=jv_edge_high_presence(input,&state,1);
        if(n>22050){low+=output*output;reference+=input*input;}}
     state=0;for(int n=0;n<44100;++n){float input=sinf(6.28318530718f*6000*n/44100),output=jv_edge_high_presence(input,&state,1);
        if(n>22050)high+=output*output;}
     assert(sqrt(low/reference)<1.01 && sqrt(high/reference)>1.12 && sqrt(high/reference)<1.2);}
    // Edge responds separately to each unison voice's matrix modulation.
    {jv_engine *r=jv_create();assert(r);jv_seed(r,1234);jv_control(r,JV_CTRL_BUZZ,.5);
     jv_control(r,JV_CTRL_UNISON,1);jv_control(r,JV_CTRL_VOICES,7.0/63);jv_text(r,"aaaa",LG_RU);
     jv_mod_config c;jv_mod_defaults(&c);c.slots[0]=(jv_mod_slot){JV_MS_RANDOM_VOICE,5,.5f};jv_mod_configure(r,&c);
     jv_note_on(r,0,60,100,0,1);float l[JV_BLOCK],rr[JV_BLOCK];jv_render_stereo(r,l,rr);
     int above=0,below=0;for(int k=1;k<=8;++k){float random=r->mod_voice[k].random_voice;
        assert(fabsf(r->edge_clip_mix[k]-fmaxf(random,0))<1e-5f);above+=random>0;below+=random<=0;}
     assert(above && below);jv_destroy(r);}
    // Both Edge extremes keep the external carrier's stereo channels separate.
    for(int extreme=0;extreme<2;++extreme){jv_engine *r=jv_create();assert(r);jv_seed(r,1234);
     jv_control(r,JV_CTRL_BUZZ,extreme);jv_control(r,JV_CTRL_BREATH,0);jv_control(r,JV_CTRL_EXT_INPUT,1);jv_text(r,"aaaa",LG_RU);
     jv_note_on(r,0,60,100,0,1);float in_l[JV_BLOCK]={0},in_r[JV_BLOCK],l[JV_BLOCK],rr[JV_BLOCK];double le=0,re=0;
     for(int b=0;b<250;++b){for(int i=0;i<JV_BLOCK;++i)in_r[i]=.1f*sinf(6.28318530718f*220*(b*JV_BLOCK+i)/44100);
        jv_render_input(r,in_l,in_r,l,rr);if(b>50)for(int i=0;i<JV_BLOCK;++i){assert(isfinite(l[i]) && isfinite(rr[i]));le+=l[i]*l[i];re+=rr[i]*rr[i];}}
     assert(re>1e-5 && re>le*100);jv_destroy(r);}
    // Voice Pitch routes per-voice modulation across +/-24 semitones;
    // the original Pitch destination remains +/-12 for existing vibrato.
    for(int sign=-1;sign<=1;sign+=2){jv_engine *r=jv_create();assert(r);jv_seed(r,1234);
     jv_text(r,"aaaa",LG_EN);jv_mod_config c;jv_mod_defaults(&c);
     c.slots[0]=(jv_mod_slot){JV_MS_EXPRESSION,JV_CONTROL_COUNT+8,(float)sign};jv_mod_configure(r,&c);
     jv_mod_expression(r,0,1);jv_note_on(r,0,60,100,0,1);float out[JV_BLOCK];
     for(int b=0;b<100;++b)jv_render(r,out);
     assert(fabs(r->mod_pitch[1]-sign*24)<.01);jv_destroy(r);}
    // Retuning attenuates only the frication source, then restores it.
    {float level=jv_fric_transition(1,3700,3750);assert(level>.34f && level<.36f);
     float stationary=jv_fric_transition(1,0,0);assert(stationary==1);
     for(int n=0;n<100;++n)level=jv_fric_transition(level,0,0);
     assert(level>.999f);}
    // Hiss shifts only the frication-weighted F4 contribution.
    {jv_hiss_ratio_q16=65536;assert(jv_hiss_scale(65536,32767)==65536);
     jv_hiss_ratio_q16=32768;assert(jv_hiss_scale(65536,0)==65536);
     assert(abs((int)jv_hiss_scale(65536,32767)-32768)<=2);
     jv_hiss_ratio_q16=131072;assert(abs((int)jv_hiss_scale(65536,32767)-131072)<=2);}
    // Matrix Random (voice) can move Hiss independently across a unison.
    {jv_engine *r=jv_create();assert(r);jv_seed(r,1234);jv_control(r,JV_CTRL_UNISON,1);jv_control(r,JV_CTRL_VOICES,7.0/63);
     jv_text(r,"ssss",LG_EN);jv_mod_config c;jv_mod_defaults(&c);
     c.slots[0]=(jv_mod_slot){JV_MS_RANDOM_VOICE,38,.5f};jv_mod_configure(r,&c);
     jv_note_on(r,0,60,100,0,1);float l[JV_BLOCK],rr[JV_BLOCK];
     for(int b=0;b<200;++b){jv_render_stereo(r,l,rr);for(int i=0;i<JV_BLOCK;++i)assert(isfinite(l[i]) && isfinite(rr[i]));}
     int above=0,below=0;for(int k=1;k<=8;++k){above+=r->hiss_smooth[k]>.51;below+=r->hiss_smooth[k]<.49;}
     assert(above && below);jv_destroy(r);}
    // Join "vyshel" to a held "pyat'" to exercise the Choir frication transition.
    for(int choir=0;choir<2;++choir){jv_engine *r=jv_create();assert(r);jv_seed(r,1234);
     jv_control(r,JV_CTRL_UNISON,1);jv_control(r,JV_CTRL_VOICES,4.0/63);jv_control(r,JV_CTRL_CHOIR,choir ? .24:0);jv_control(r,JV_CTRL_ARTIC,1);
     jv_text(r,"chetyre pyat' vyshel",LG_RU);float l[JV_BLOCK],rr[JV_BLOCK];int found_v=0,found_sh=0,reduced=0;
     for(int b=0;b<1300;++b){if(b%220==0){int n=b/220;jv_note_on(r,0,60+(n%3)*2,100,0,n+1);}
        if(b%220==175 && b/220!=3){int n=b/220;jv_note_off(r,0,60+(n%3)*2,n+1);}
        if(b==4*220+1)jv_note_off(r,0,60,4);
        jv_render_stereo(r,l,rr);
        for(int k=1;k<=5;++k)if(trk[k].voice.active){const sing_t *p=r->choir[k].initialized ? &r->choir[k].audible:&sing[k];
           int phoneme=sing_phon(p);if(phoneme==PH_V)found_v=1;if(phoneme==PH_SH)found_sh=1;
           if((phoneme==PH_V || phoneme==PH_SH) && r->fric_noise_level[k]<.95f)reduced=1;}}
     assert(found_v && found_sh && (!choir || reduced));jv_destroy(r);}
    // Zerfall moves adjacent formants in different directions and is neutral at zero.
    jv_zerfall_amount=.5;assert(jv_zerfall_scale(16000,0)==16000);
    jv_zerfall_amount=1;assert(jv_zerfall_scale(16000,0)<16000 && jv_zerfall_scale(16000,1)>16000);
    assert(jv_zerfall_scale(16000,2)<16000 && jv_zerfall_scale(16000,3)>16000);
    jv_zerfall_amount=0;assert(jv_zerfall_scale(16000,0)>16000 && jv_zerfall_scale(16000,1)<16000);
    jv_zerfall_amount=.5;
    // Tracking is fixed at zero, original at centre and exact 1:1 at full.
    { double controls[JV_CONTROL_COUNT]={0};jv_control_values=controls;
      assert(jv_formant_follow_offset(192)==0 && jv_formant_follow_offset(-192)==0);
      controls[JV_CTRL_FORMANT_TRACK]=.5;assert(jv_formant_follow_offset(192)==((30*192*516)>>16));
      controls[JV_CTRL_FORMANT_TRACK]=1;assert(jv_formant_follow_offset(192)==192 && jv_formant_follow_offset(-192)==-192);
      jv_control_values=NULL;
    }
    // The external carrier has fixed +18 dB calibration (+6 dB from 0.4.9).
    assert(abs(jv_excitation(.1f,32768,12000.f * 7.943282347f)-9531)<3);
    // Grain is a sine ring modulator, logarithmically sweeping 2 kHz to 10 Hz;
    // at zero the original noise is bit-identical.
    { double controls[JV_CONTROL_COUNT]={0};jv_grain_state grain={0};
      jv_control_values=controls;jv_grain=&grain;jv_grain_prepare(&grain,0);
      assert(jv_grain_noise(12345)==12345);
      controls[JV_CTRL_GRAIN]=1;grain.mix=1;jv_grain_prepare(&grain,1);
      assert(fabs((double)grain.step*JV_SAMPLE_RATE/4294967296.0-10)<.01);
      int positive=0,negative=0;double power=0;
      for(int n=0;n<JV_SAMPLE_RATE;++n){int sample=jv_grain_noise(10000);positive+=sample>9000;negative+=sample< -9000;power+=(double)sample*sample;}
      assert(positive>0 && negative>0 && power/(JV_SAMPLE_RATE*1e8)>.98 && power/(JV_SAMPLE_RATE*1e8)<1.02);
      grain.mix=(float)(log(40.0)/log(200.0));jv_grain_prepare(&grain,grain.mix);
      assert(fabs((double)grain.step*JV_SAMPLE_RATE/4294967296.0-50)<.02);
      grain.mix=0;jv_grain_prepare(&grain,1);
      assert(fabs((double)grain.step*JV_SAMPLE_RATE/4294967296.0-2000)<.02);
      jv_control_values=NULL;jv_grain=NULL;
    }
    // Quiet release samples keep their fractional precision after the voice gain.
    vmod_t quiet={0};quiet.amp0=quiet.amp1=24;double oldError=0,newError=0;
    for(int i=-25000;i<=25000;i+=137){
        double ideal=(double)i*24*VOICE_FS*23/(1073741824.0*8);
        double old=((((i*amp_at(&quiet,0))>>15)*VOICE_FS>>15)*23)>>3;
        double precise=(double)(((int64_t)i*amp_at(&quiet,0)*VOICE_FS*23)>>21)/4096;
        oldError+=(old-ideal)*(old-ideal);newError+=(precise-ideal)*(precise-ideal);
    }
    assert(newError<oldError*.001);
    uint8_t codes[SW_MAX],kinds[SW_MAX];
    assert(sy_ext(LG_RU,"y",1,codes,kinds)==1 && codes[0]==PH_UH && kinds[0]!=TK_C);
    assert(sy_ext(LG_RU,"e",1,codes,kinds)==1 && codes[0]==PH_E);
    assert(sy_ext(LG_RU,"eh",2,codes,kinds)==1 && codes[0]==PH_EH);
    assert(sy_ext(LG_RU,"ye",2,codes,kinds)==2 && codes[0]==PH_Y && codes[1]==PH_E);
    assert(sy_ext(LG_RU,"vecher",6,codes,kinds)==5 && codes[1]==PH_E && codes[3]==PH_E);
    assert(sy_ext(LG_GN,"y",1,codes,kinds)==1 && codes[0]==PH_UH);
    assert(sy_ext(LG_FR,"r",1,codes,kinds)==1 && codes[0]==PH_RT && jv_phon(LG_FR,PH_RT)->cls==PC_TAP);
    {uint32_t ns=0;
     assert(sy_word(LG_EN,"man",3,codes,&ns)==3 && ns==1 &&
            codes[0]==(SYB|PH_M) && codes[1]==PH_EN_AE_BACK && codes[2]==PH_N);
     assert(sy_word(LG_EN,"map",3,codes,&ns)==3 && codes[1]==PH_AE);}
    // German double R is one tap; English R stays a rhotic liquid.
    assert(sy_ext(LG_DE,"herren",6,codes,kinds)==5 && codes[0]==PH_H && codes[2]==PH_RT && codes[3]==PH_E);
    {char normalized[24];uint32_t ns=0;
     assert(sy_norm_lang(LG_DE,"rRrR",5,normalized,sizeof normalized)==4 && !strcmp(normalized,"rRrR"));
     assert(sy_word(LG_DE,normalized,4,codes,&ns)==2 && (codes[0]&63)==PH_RR && (codes[1]&63)==PH_RR);
     assert(sy_word(LG_DE,"arRa",4,codes,&ns)==3 && (codes[1]&63)==PH_RR);
     assert(sy_word(LG_DE,"rr",2,codes,&ns)==1 && (codes[0]&63)==PH_RT);
     assert(jv_phon(LG_DE,PH_RR)==jv_phon(LG_RU,PH_RR) && jv_phon(LG_DE,PH_RR)->cls==PC_TRL);}
    {char normalized[24];uint32_t ns=0;
     assert(sy_norm_lang(LG_DE,"zZonne",7,normalized,sizeof normalized)==6 && !strcmp(normalized,"zZonne"));
     assert(sy_word(LG_DE,normalized,6,codes,&ns)>0 && (codes[0]&63)==PH_Z);
     assert(sy_word(LG_DE,"zZ",2,codes,&ns)==1 && (codes[0]&63)==PH_Z);
     assert(sy_word(LG_DE,"zeit",4,codes,&ns)>0 && (codes[0]&63)==PH_TS);
     assert(sy_word(LG_DE,"sonne",5,codes,&ns)>0 && (codes[0]&63)==PH_S);
     for(int lang=LG_ES;lang<LG_N;++lang){
        uint32_t count=sy_word(lang,"zh",2,codes,&ns);assert(count==1 && (codes[0]&63)==PH_ZH);
        count=sy_word(lang,"azha",4,codes,&ns);int found=0;
        for(uint32_t i=0;i<count;++i)found+=(codes[i]&63)==PH_ZH;
        assert(found==1);
     }}
    assert(sy_ext(LG_DE,"heute",5,codes,kinds)>=3 && codes[0]==PH_H);
    assert(jv_h_aspiration(LG_DE,PH_H,16000)==4000 && jv_h_aspiration(LG_EN,PH_H,16000)==4000);
    assert(jv_h_aspiration(LG_DE,PH_X,16000)==16000 && jv_h_aspiration(LG_RU,PH_H,16000)==16000);
    assert(jv_phon(LG_DE,PH_RT)->cls==PC_TAP && jv_phon(LG_DE,PH_RT)->dur==55 && jv_phon(LG_DE,PH_RT)->f2>PHON[PH_RT].f2);
    assert(jv_phon(LG_EN,PH_RA)->cls==PC_LIQ && jv_phon(LG_EN,PH_RA)->f2>PHON[PH_RA].f2 && jv_phon(LG_EN,PH_RA)->f3<PHON[PH_RA].f3 && jv_phon(LG_EN,PH_RA)->dur>PHON[PH_RA].dur);
    for(int lang=LG_ES;lang<LG_N;++lang)if(lang!=LG_RU)
        for(int c=0;c<PH_COUNT;++c)if(!(((lang==LG_DE || lang==LG_FR) && c==PH_RT)||(lang==LG_EN && c==PH_RA)))assert(jv_phon(lang,c)==&PHON[c]);
    jv_engine *e=jv_create();assert(e);int i[3],y[3],eh[3],ee[3];
    // Initial German ST is pronounced SHT; medial ST keeps its usual sound.
    {uint32_t ns=0;uint32_t n=sy_word(LG_DE,"sterne",6,codes,&ns);
     assert(n>1 && (codes[0]&63)==PH_SH && (codes[1]&63)==PH_T);
     n=sy_word(LG_DE,"ast",3,codes,&ns);assert(n>=3 && (codes[1]&63)==PH_S && (codes[2]&63)==PH_T);}
    {unsigned char langs[LYR_LEN]={0};const char *text="ma me mu";
     langs[0]=0x80|LG_EN;langs[1]=LG_EN;langs[3]=0x80|LG_DE;langs[4]=LG_DE;langs[6]=0x80|LG_FR;langs[7]=LG_FR;
     unsigned short speeds[LYR_LEN]={0};speeds[0]=speeds[1]=90;speeds[3]=speeds[4]=200;speeds[6]=speeds[7]=600;
     jv_text_languages(e,text,LG_RU,langs,speeds);jv_note_on(e,0,60,100,0,1);assert(jv_current_language(e)==LG_EN && sing[1].jv_word_lang==LG_EN && sing[1].jv_word_speed==90);
     jv_note_on(e,0,62,100,0,2);assert(jv_current_language(e)==LG_DE && sing[2].jv_word_lang==LG_DE && sing[2].jv_word_speed==200);
     unsigned short positions[LYR_LEN];for(int k=0;k<LYR_LEN;++k)positions[k]=(unsigned short)(k<=8?k:8);
     uint32_t phase=trk[2].voice.history.phase;unsigned cursor=jv_position(e);
     jv_retarget_languages(e,text,text,LG_EN,langs,speeds,positions);
     assert(jv_current_language(e)==LG_EN && jv_position(e)==cursor && trk[2].voice.history.phase==phase);
     jv_note_on(e,0,64,100,0,3);assert(jv_current_language(e)==LG_FR && sing[3].jv_word_lang==LG_FR && sing[3].jv_word_speed==600);
     assert(jv_line_finished(e));jv_reset(e);}
    {sing_t speed={0};sing_io_t timing={0};speed.jv_word_speed=100;jv_speed_cons(&speed,&timing);int normal=sy_cx;
     speed.jv_word_speed=10;jv_speed_cons(&speed,&timing);assert(sy_cx<normal);
     speed.jv_word_speed=90;jv_speed_cons(&speed,&timing);assert(sy_cx<normal);
     speed.jv_word_speed=200;jv_speed_cons(&speed,&timing);assert(sy_cx>normal);
     speed.jv_word_speed=600;jv_speed_cons(&speed,&timing);int slow=sy_cx;assert(slow>normal);
     speed.jv_word_speed=1000;jv_speed_cons(&speed,&timing);assert(sy_cx>slow && sy_cx==576);
     speed.jv_word_speed=5000;jv_speed_cons(&speed,&timing);assert(sy_cx==576);
     speed.np=2;speed.nu=1;speed.ph[0]=PH_S;
     speed.native[0]=(native_span){.entry=REPEAT_SSI,.count=16};
     phoneme_clock_enter(&speed,LG_EN);
     assert(speed.native_blocks==sy_ms(16u*4*NATIVE_FRAME_MS*10) && speed.tb==speed.native_blocks);
     speed.jv_word_speed=0;sy_cx=23;jv_speed_cons(&speed,&timing);assert(sy_cx==23);}
    {jv_text(e,"ma",LG_EN);jv_note_on(e,0,60,100,0,1);jv_note_on(e,0,64,100,1,2);
     for(int k=1;k<=2;++k)sing[k].i=sing[k].np-1;
     sing[2].i=0; /* Only the oldest held voice determines line advancement. */
     assert(jv_follow_at_end(e));uint32_t phase1=trk[1].voice.history.phase,phase2=trk[2].voice.history.phase;
     jv_text(e,"me",LG_EN);jv_follow_new_line(e);
     assert(!strcmp(sing[1].w,"me") && !strcmp(sing[2].w,"me"));
     assert(trk[1].voice.history.phase==phase1 && trk[2].voice.history.phase==phase2 && trk[1].voice.gate && trk[2].voice.gate);
     float block[JV_BLOCK];jv_render(e,block);assert(!strcmp(sing[1].w,"me"));jv_reset(e);}
    // C-1 advances held notes on their existing oscillators, without retrigger.
    {jv_text(e,"mama",LG_EN);jv_note_on(e,0,60,100,0,1);jv_note_on(e,0,64,100,1,2);
     float block[JV_BLOCK];for(int k=0;k<150;++k)jv_render(e,block);
     assert(sing_phon(&sing[1])==PH_AE && sing_phon(&sing[2])==PH_AE);
     sing[2].i=0;assert(sing_phon(&sing[2])==PH_M); /* Previously desynchronised. */
     uint32_t phase1=trk[1].voice.history.phase,phase2=trk[2].voice.history.phase;int env1=trk[1].voice.env_out,env2=trk[2].voice.env_out;
     jv_follow(e);assert(sing_phon(&sing[1])==PH_M && sing_phon(&sing[2])==PH_M);
     assert(trk[1].voice.history.phase==phase1 && trk[2].voice.history.phase==phase2 && trk[1].voice.env_out==env1 && trk[2].voice.env_out==env2);
     jv_note_off(e,0,60,1);int old=sing_phon(&sing[1]);jv_follow(e);assert(sing_phon(&sing[1])==old && sing_phon(&sing[2])==PH_AE);jv_reset(e);}
    // Choir holds a follower's old phoneme while C-1 advances the leader,
    // then catches up within one second without restarting either oscillator.
    {jv_engine *a=jv_create(),*b=jv_create();assert(a && b);jv_seed(a,1234);jv_seed(b,1234);jv_reset(a);jv_reset(b);
     jv_control(b,JV_CTRL_CHOIR,1);jv_text(a,"mama",LG_EN);jv_text(b,"mama",LG_EN);
     jv_note_on(a,0,60,100,0,1);jv_note_on(b,0,60,100,0,1);float x[JV_BLOCK],y[JV_BLOCK];
     for(int n=0;n<350;++n){jv_render(a,x);jv_render(b,y);for(int k=0;k<JV_BLOCK;++k)assert(x[k]==y[k]);}
     jv_destroy(a);jv_destroy(b);}
    {jv_engine *a=jv_create(),*b=jv_create();assert(a && b);jv_seed(a,1234);jv_seed(b,1234);jv_reset(a);jv_reset(b);
     for(int n=0;n<2;++n){jv_engine *p=n?b:a;jv_control(p,JV_CTRL_UNISON,1);jv_control(p,JV_CTRL_VOICES,3.0/63);jv_text(p,"mama",LG_EN);jv_note_on(p,0,60,100,0,1);}
     jv_control(b,JV_CTRL_CHOIR,1);float x[JV_BLOCK],y[JV_BLOCK];double difference=0;
     for(int n=0;n<800;++n){jv_render(a,x);jv_render(b,y);}jv_follow(a);jv_follow(b);
     for(int n=0;n<700;++n){jv_render(a,x);jv_render(b,y);for(int k=0;k<JV_BLOCK;++k){assert(isfinite(y[k]));difference+=fabs(x[k]-y[k]);}}
     assert(difference>.01);jv_destroy(a);jv_destroy(b);}
    {jv_reset(e);jv_seed(e,1234);jv_control(e,JV_CTRL_CHOIR,1);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,3.0/63);
     jv_text(e,"mama",LG_EN);jv_note_on(e,0,60,100,0,1);float block[JV_BLOCK];
     for(int n=0;n<800;++n)jv_render(e,block);
     assert(sing_phon(&sing[1])==PH_AE);
     for(int k=2;k<=4;++k)assert(e->choir[k].initialized && sing_phon(&e->choir[k].audible)==PH_AE);
     uint32_t phase=trk[2].voice.history.phase;jv_follow(e);jv_render(e,block);
     assert(sing_phon(&sing[1])==PH_M && trk[2].voice.history.phase!=phase);
     int waiting=0;for(int k=2;k<=4;++k)waiting+=e->choir[k].count>0 && sing_phon(&e->choir[k].audible)==PH_AE;
     assert(waiting>0);
     for(int n=0;n<1400;++n)jv_render(e,block);
     for(int k=2;k<=4;++k)assert(!e->choir[k].count && sing_phon(&e->choir[k].audible)==sing_phon(&sing[k]));
     jv_note_off(e,0,60,1);for(int n=0;n<2000;++n)jv_render(e,block);assert(!jv_active(e));jv_reset(e);}
    // A later note starts with the currently sounding phoneme and catches up.
    {jv_reset(e);jv_seed(e,1234);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,3.0/63);jv_text(e,"mama",LG_EN);
     jv_note_on(e,0,60,100,0,1);float block[JV_BLOCK];
     for(int j=0;j<4;++j)assert(e->choir_timbre[1][j]==0);
     assert(e->choir_timbre[2][0]!=e->choir_timbre[2][1]);
     float saved=e->choir_timbre[2][0];
     for(int n=0;n<10;++n)jv_render(e,block);
     assert(e->choir_timbre_amount[2]==0);
     jv_control(e,JV_CTRL_CHOIR,.3);for(int n=0;n<100;++n)jv_render(e,block);
     assert(e->choir_timbre_amount[2]>.999f && e->choir_timbre[2][0]==saved);
     jv_control(e,JV_CTRL_CHOIR,1);for(int n=0;n<10;++n)jv_render(e,block);
     assert(e->choir_timbre_amount[2]>.999f && e->choir_timbre_amount[2]<=1);
     jv_control(e,JV_CTRL_CHOIR,0);for(int n=0;n<100;++n)jv_render(e,block);
     assert(e->choir_timbre_amount[2]==0);jv_reset(e);}
    {jv_reset(e);jv_seed(e,1234);jv_control(e,JV_CTRL_CHOIR,1);jv_text(e,"ma me",LG_EN);
     jv_note_on(e,0,60,100,0,1);float block[JV_BLOCK];for(int n=0;n<200;++n)jv_render(e,block);
     int first=sing_phon(&sing[1]);jv_note_on(e,0,64,100,0,2);
     assert(e->choir[2].initialized && e->choir[2].count>0 && sing_phon(&e->choir[2].audible)==first);
     for(int n=0;n<1500;++n)jv_render(e,block);
     assert(!e->choir[2].count && sing_phon(&e->choir[2].audible)==sing_phon(&sing[2]));jv_reset(e);}
    {jv_reset(e);jv_seed(e,1234);jv_control(e,JV_CTRL_CHOIR,1);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,1);
     jv_text(e,"mama",LG_EN);jv_note_on(e,0,60,100,0,1);float block[JV_BLOCK];
     for(int n=0;n<300;++n)jv_render(e,block);assert(jv_active(e)==64);
     jv_follow(e);jv_render(e,block);int waiting=0;
     for(int k=2;k<=64;++k)waiting+=e->choir[k].count>0;
     assert(waiting>0);for(int k=0;k<JV_BLOCK;++k)assert(isfinite(block[k]));jv_reset(e);}
    // Choir switches the frication target without an audible long sweep;
    // the noise transition still dampens large changes.
    for(int amount=0;amount<2;++amount)for(int layers=5;layers<=32;layers=32){
        jv_reset(e);jv_seed(e,1234);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,(layers-1)/63.0);
        jv_control(e,JV_CTRL_CHOIR,amount ? 1:.24);jv_text(e,"a vyshel",LG_RU);
        int previous_ff[65]={0},previous_fb[65]={0},seen_v=0,reached_v=0,max_jump=0,damped=0;
        float block[JV_BLOCK];jv_note_on(e,0,60,100,0,1);
        for(int n=0;n<1100;++n){if(n==220)jv_note_on(e,0,62,100,0,2);jv_render(e,block);
            for(int k=2;k<=layers;++k){if(!trk[k].voice.active || trk[k].voice.age!=2 || !e->choir[k].initialized)continue;
                const sing_t *s=&e->choir[k].audible;
                if(previous_ff[k]){int a=abs(s->ff-previous_ff[k]),b=abs(s->fb-previous_fb[k]);
                    if(a>max_jump)max_jump=a;if(b>max_jump)max_jump=b;
                    if((a>1000 || b>1000) && e->fric_noise_level[k]<.9f)damped=1;}
                previous_ff[k]=s->ff;previous_fb[k]=s->fb;
                if(sing_phon(s)==PH_V){seen_v=1;if(s->ff>6000)reached_v=1;}}
            for(int k=0;k<JV_BLOCK;++k)assert(isfinite(block[k]));}
        assert(seen_v && reached_v && max_jump>1000 && damped);if(layers==32)break;
    }
    jv_reset(e);
    // CHORDS joins the currently sounding phoneme instead of consuming a new syllable.
    {jv_control(e,JV_CTRL_CHORDS,1);jv_text(e,"mama",LG_EN);jv_note_on(e,0,60,100,0,1);
     float block[JV_BLOCK];for(int k=0;k<150;++k)jv_render(e,block);
     int first=sing_phon(&sing[1]);unsigned pos=jv_position(e);assert(first==PH_AE);
     jv_note_on(e,0,64,100,0,2);assert(sing_phon(&sing[2])==first && jv_position(e)==pos);
     jv_follow(e);assert(sing_phon(&sing[1])==PH_M && sing_phon(&sing[2])==PH_M);
     jv_note_off(e,0,60,1);jv_note_off(e,0,64,2);jv_note_on(e,0,67,100,0,3);
     assert(jv_position(e)>pos);jv_reset(e);jv_control(e,JV_CTRL_CHORDS,0);}
    // Red CHORDS starts the current syllable again on each added note.
    {jv_control(e,JV_CTRL_CHORDS,.5);jv_text(e,"mama",LG_EN);jv_note_on(e,0,60,100,0,1);
     float block[JV_BLOCK];for(int k=0;k<150;++k)jv_render(e,block);
     assert(sing_phon(&sing[1])==PH_AE);unsigned pos=jv_position(e);
     jv_note_on(e,0,64,100,0,2);
     assert(sing_phon(&sing[1])==PH_AE && sing_phon(&sing[2])==PH_M && jv_position(e)==pos);
     jv_follow(e);assert(sing_phon(&sing[1])==PH_M && sing_phon(&sing[2])==PH_M);
     jv_reset(e);jv_control(e,JV_CTRL_CHORDS,0);}
    {jv_control(e,JV_CTRL_CHORDS,1);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,3.0/63);jv_text(e,"mama",LG_EN);
     jv_note_on(e,0,60,100,0,1);float block[JV_BLOCK];for(int k=0;k<150;++k)jv_render(e,block);
     int first=sing_phon(&sing[1]);jv_note_on(e,0,64,100,0,2);
     for(int k=1;k<=4;++k)assert(trk[k].voice.note==64 && sing_phon(&sing[k])==first);
     jv_reset(e);jv_control(e,JV_CTRL_CHORDS,0);jv_control(e,JV_CTRL_UNISON,0);jv_control(e,JV_CTRL_VOICES,7.0/63);}
    {jv_control(e,JV_CTRL_CHORDS,1);jv_control(e,JV_CTRL_MONO,1);jv_text(e,"mama",LG_EN);
     jv_note_on(e,0,60,100,0,1);float block[JV_BLOCK];for(int k=0;k<150;++k)jv_render(e,block);
     int first=sing_phon(&sing[1]);jv_note_on(e,0,64,100,0,2);
     assert(trk[1].voice.note==64 && sing_phon(&sing[1])==first);
     jv_reset(e);jv_control(e,JV_CTRL_CHORDS,0);jv_control(e,JV_CTRL_MONO,0);}
    {uint32_t ns=0;uint32_t n=sy_word(LG_EN,"gentlemen",9,codes,&ns);assert(n>0 && ns==3 && (codes[0]&63)==PH_J);
     n=sy_word(LG_EN,"gentleman",9,codes,&ns);assert(n>0 && ns==3 && (codes[0]&63)==PH_J);}
    {sing_t gentle={0};gentle.np=3;gentle.nu=1;gentle.ph[0]=PH_T;gentle.ph[1]=PH_AX;gentle.ph[2]=PH_L;
     assert(jv_en_weak_t(LG_EN,&gentle,PH_T) && !jv_en_weak_t(LG_DE,&gentle,PH_T));
     gentle.ph[1]=PH_EH;gentle.ntel_spelling=sy_ntel_spelling(LG_EN,"jentelmen");assert(jv_en_weak_t(LG_EN,&gentle,PH_T));
     gentle.ntel_spelling=sy_ntel_spelling(LG_EN,"hotel");assert(!jv_en_weak_t(LG_EN,&gentle,PH_T));
     gentle.ntel_spelling=sy_ntel_spelling(LG_EN,"continental");assert(!jv_en_weak_t(LG_EN,&gentle,PH_T));gentle.ph[1]=PH_AX;
     for(int slow=0;slow<2;++slow){sy_cx=slow?137:0;gentle.st=1;phoneme_clock_enter(&gentle,LG_EN);assert(gentle.tb==(sy_ms(8)|1u));
         gentle.st=2;phoneme_clock_enter(&gentle,LG_EN);assert(gentle.tb==(sy_ms(1)|1u));}
     gentle.i=0;gentle.st=1;phoneme_clock_advance(&gentle,LG_EN);assert(gentle.i==1 && gentle.st==0);
     sy_cx=0;gentle.i=0;gentle.ph[0]=PH_J;gentle.st=1;phoneme_clock_enter(&gentle,LG_EN);assert(gentle.tb==(sy_ms(90)|1u));}
    {sing_t kraft={0};kraft.np=3;kraft.i=1;kraft.ph[0]=PH_K;kraft.ph[1]=PH_RT;kraft.ph[2]=PH_A;
     assert(jv_de_r_cluster(LG_DE,&kraft,PH_RT) && !jv_de_r_cluster(LG_EN,&kraft,PH_RT));
     assert(jv_phon(LG_DE,PH_RT)->cls==PC_TAP && jv_phon(LG_DE,PH_RT)->f2==1650);
     kraft.i=0;assert(jv_de_kr_onset(LG_DE,&kraft,PH_K) && !jv_de_kr_onset(LG_EN,&kraft,PH_K));
     sy_cx=256;kraft.st=1;phoneme_clock_enter(&kraft,LG_DE);assert(kraft.tb<=(sy_ms(8)|1u));
     kraft.st=2;phoneme_clock_enter(&kraft,LG_DE);assert(kraft.tb<=(sy_ms(6)|1u));sy_cx=0;
     kraft.ph[1]=PH_A;assert(!jv_de_kr_onset(LG_DE,&kraft,PH_K));
     kraft.i=1;kraft.ph[1]=PH_RT;
     kraft.ph[0]=PH_F;assert(!jv_de_r_cluster(LG_DE,&kraft,PH_RT));}
    // The German tap has its own voicing target, independent of Clarity.
    // Its loudness must not leap when Clarity moves from full to zero.
    {double r_energy[2]={0,0};
     for(int low=0;low<2;++low){
        jv_reset(e);jv_seed(e,1234);jv_control(e,JV_CTRL_ARTIC,low ? 0:1);jv_text(e,"ra",LG_DE);
        jv_note_on(e,0,60,100,0,1);float block[JV_BLOCK];int r_blocks=0,seen_a=0;
        for(int k=0;k<200;++k){jv_render(e,block);const sing_t *p=sing_view(&trk[1]);
            if(sing_phon(p)==PH_RT){++r_blocks;for(int j=0;j<JV_BLOCK;++j){assert(isfinite(block[j]));r_energy[low]+=block[j]*block[j];}}
            if(r_blocks && sing_phon(p)==PH_A)seen_a=1;}
        assert(r_blocks>2 && seen_a);}
     assert(r_energy[0]>1e-8 && fabs(r_energy[0]-r_energy[1])/r_energy[0]<.05);}
    // K in German KR is gentler than a normal K, in the singing voice.
    {int peaks[2]={0,0};
        for(int word=0;word<2;++word){jv_reset(e);jv_control(e,JV_CTRL_SPEECH_RATE,.57);
            jv_text(e,word ? "ka":"kra",LG_DE);jv_note_on(e,0,60,100,0,1);float block[JV_BLOCK];
            for(int k=0;k<200;++k){jv_render(e,block);const sing_t *p=sing_view(&trk[1]);
                if(sing_phon(p)==PH_K && p->st>0 && p->gf>peaks[word])peaks[word]=p->gf;}}
        assert(peaks[0]>0 && peaks[0]*3<peaks[1]*2);}
    {jv_reset(e);jv_control(e,JV_CTRL_SPEECH_RATE,.57);jv_text(e,"kraftwerk",LG_DE);
        jv_note_on(e,0,60,100,0,1);int r_blocks=0,voiced_r=0,heard_a=0;float block[JV_BLOCK];
        for(int k=0;k<400;++k){jv_render(e,block);const sing_t *p=sing_view(&trk[1]);
            if(sing_phon(p)==PH_RT && jv_de_r_cluster(LG_DE,p,PH_RT)){++r_blocks;if(p->gv>20000)voiced_r=1;}
            if(r_blocks && sing_phon(p)==PH_A)heard_a=1;}
        assert(r_blocks>0 && voiced_r && heard_a && trk[1].voice.note==60);}
    // Real consecutive notes: a weak T has a short, quiet burst and must
    // not inherit the previous syllable's J noise, even at slow Speech Rate.
    {const char *words[]={"gentleman","gentlemen","jentelmen"};
     for(int mono=0;mono<2;++mono)for(int slow=0;slow<2;++slow)for(int word=0;word<3;++word){
        jv_reset(e);jv_control(e,JV_CTRL_MONO,mono);jv_control(e,JV_CTRL_SPEECH_RATE,slow?.57:32.0/127);jv_text(e,words[word],LG_EN);
        jv_note_on(e,0,60,100,0,1);float block[JV_BLOCK];for(int k=0;k<160;++k)jv_render(e,block);
        jv_note_on(e,0,62,100,0,2);int saw_burst=0,saw_asp=0,saw_vowel=0,peak_noise=0,burst_blocks=0;
        for(int k=0;k<200;++k){jv_render(e,block);const sing_t *p=sing_view(&trk[mono?1:2]);int ph=sing_phon(p);
            if(ph==PH_T){if(p->gf>peak_noise)peak_noise=p->gf;if(p->st==1){saw_burst=1;++burst_blocks;}}
            if(ph==PH_T && p->st==2)saw_asp=1;if(ph==(word==2?PH_EH:PH_AX))saw_vowel=1;}
        assert(saw_burst && !saw_asp && saw_vowel && burst_blocks<=8 && peak_noise>0 && peak_noise<=600);}}
    // C-1 can also reach that T on an already sounding voice. Preserve its
    // current noise gain so the next DSP block can fade it without a click.
    {jv_reset(e);jv_control(e,JV_CTRL_MONO,0);jv_text(e,"gentleman",LG_EN);jv_note_on(e,0,60,100,0,1);
     float block[JV_BLOCK];for(int k=0;k<100 && !(sing_phon(&sing[1])==PH_J && sing[1].gf>0);++k)jv_render(e,block);
     assert(sing_phon(&sing[1])==PH_J && sing[1].gf>0);
     jv_follow(e);jv_follow(e);assert(sing_phon(&sing[1])==PH_N);int old_noise=sing[1].gf;
     jv_follow(e);assert(sing_phon(&sing[1])==PH_T && sing[1].gf==old_noise);}
    jv_reset(e);
    {jv_reset(e);jv_text(e,"heute",LG_DE);jv_note_on(e,0,60,100,0,1);
        float block[JV_BLOCK];jv_render(e,block);int first=sing_view(&trk[1])->ga;
        for(int k=0;k<4;++k)jv_render(e,block);
        int later=sing_view(&trk[1])->ga;assert(first>0 && later>first && sing_phon(sing_view(&trk[1]))==PH_H);}
    jv_reset(e);
    // New minimum has a nonzero duration even for a short German burst.
    voice_settings timing = {0};
    set_voice_control(&timing, JV_CTRL_SPEECH_RATE, 0);
    assert(timing.consonant_duration == 6);
    set_voice_control(&timing, JV_CTRL_SPEECH_RATE, 32. / 127);
    assert(timing.consonant_duration == 64);
    {sing_t burst={0};burst.np=1;burst.nu=1;burst.ph[0]=PH_T;burst.st=1;sy_cx=-58;
     phoneme_clock_enter(&burst,LG_GN);assert(burst.tb>0);}
    // Each new voice starts at zero and finishes its extra 2 ms onset ramp.
    jv_text(e,"aaaa",LG_EN);jv_note_on(e,0,60,100,0,1);
    {float l[JV_BLOCK],r[JV_BLOCK];jv_render_stereo(e,l,r);assert(l[0]==0 && r[0]==0 && e->onset_frames[1]==64);
     jv_render_stereo(e,l,r);assert(e->onset_frames[1]==JV_ONSET_FRAMES);}
    jv_reset(e);
    // Last triggered word is reported in transliterated byte positions.
    jv_text(e,"pulsare kvasare",LG_EN);jv_note_on(e,0,60,100,0,1);
    {unsigned first=0,last=0;assert(jv_word_span(e,&first,&last) && first==0 && last==7);
     int found=0;for(int k=0;k<12 && !found;++k){jv_note_on(e,0,60,100,0,k+2);assert(jv_word_span(e,&first,&last));found=first==8 && last==15;}assert(found);}
    jv_reset(e);
    assert(trk[1].settings.shift==2 && fabs(pow(10000.0,e->controls[JV_CTRL_RELEASE])-32)<1e-9);
    // Velocity is fixed by default, optional per MIDI note; unison phases spread.
    jv_note_on(e,0,60,30,0,1);assert(trk[1].voice.vel==100);
    jv_control(e,JV_CTRL_VELO,1);jv_note_on(e,0,62,30,0,2);assert(trk[2].voice.vel==30);
    jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,1.0/63);jv_note_on(e,0,60,80,0,1);
    assert(e->mod_offset[1]==0 && e->mod_offset[2]==.5);
    // Bloom alternates positive and negative offsets across stereo positions.
    jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,4.0/63);jv_text(e,"aaaa",LG_RU);jv_note_on(e,0,60,100,0,1);
    {int offsets[]={192,-192,0,-192,192};for(int k=1;k<=5;++k)assert(e->formant_offset16[k]==offsets[k-1] && trk[k].voice.note==60);}
    jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,3.0/63);jv_text(e,"aaaa",LG_RU);jv_note_on(e,0,60,100,0,1);
    {float samples[JV_BLOCK];jv_render(e,samples);assert(jv_formant_offset16==0);
     jv_control(e,JV_CTRL_BLOOM,1.0/6);jv_render(e,samples);assert(jv_formant_offset16==32);
     jv_control(e,JV_CTRL_BLOOM,1.0/3);jv_render(e,samples);assert(jv_formant_offset16==64);
     jv_control(e,JV_CTRL_BLOOM,0);jv_render(e,samples);assert(jv_formant_offset16==0);}
    // Bloom spreads formants in Mono + Unison just as in poly mode.
    {float samples[JV_BLOCK];jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,3.0/63);jv_control(e,JV_CTRL_MONO,1);
     jv_control(e,JV_CTRL_BLOOM,1.0/6);jv_text(e,"aaaa",LG_RU);jv_note_on(e,0,60,100,0,1);
     jv_render(e,samples);assert(jv_formant_offset16==32 && e->controls[JV_CTRL_BLOOM]==1.0/6);
     jv_control(e,JV_CTRL_MONO,0);jv_render(e,samples);assert(jv_formant_offset16==32 && e->controls[JV_CTRL_BLOOM]==1.0/6);}
    jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,31.0/63);jv_text(e,"aaaa",LG_RU);jv_note_on(e,0,60,100,0,1);
    {int low=0,high=0;for(int k=1;k<=32;++k){assert(abs(e->formant_offset16[k])<=192);low|=e->formant_offset16[k]==-192;high|=e->formant_offset16[k]==192;}assert(low && high);}
    {int lp=0,ln=0,rp=0,rn=0;for(int k=1;k<=32;++k){
        if(e->pan_position[k]<0){lp+=e->formant_offset16[k]>0;ln+=e->formant_offset16[k]<0;}
        if(e->pan_position[k]>0){rp+=e->formant_offset16[k]>0;rn+=e->formant_offset16[k]<0;}}
     assert(lp && ln && rp && rn);}
    // Each octave has the same formant shifts on matching stereo positions.
    for(int count=4;count<=32;++count)for(int sub=0;sub<2;++sub){
        jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,(count-1)/63.0);jv_control(e,JV_CTRL_SUB,sub);
        jv_text(e,"aaaa",LG_RU);jv_note_on(e,0,60,100,0,1);
        int low=sub ? (count/2<8 ? count/2:8):0,main=count-low;
        for(int g=0;g<2;++g){int first=g ? main+1:1,n=g ? low:main;
            for(int k=0;k<n/2;++k){int a=first+k,b=first+n-1-k;
                if(n>2 || (sub && count>2))assert(e->formant_offset16[a]==e->formant_offset16[b]);}}
    }
    jv_reset(e);jv_control(e,JV_CTRL_BLOOM,1.0/6);jv_text(e,"aaaa",LG_RU);
    for(int k=0;k<3;++k)jv_note_on(e,0,60+k,100,k>0,k);
    assert(e->formant_offset16[1]==0 && e->formant_offset16[2]==192 && e->formant_offset16[3]==-192);
    {float samples[JV_BLOCK];jv_render(e,samples);assert(jv_formant_offset16==-32);}
    // Unison compensation belongs to the launched stack, including fade tails.
    {float samples[JV_BLOCK],low=powf(10.f,-12.f/20);
     jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,0);jv_text(e,"aaaa",LG_RU);jv_note_on(e,0,60,100,0,1);
     assert(e->unison_voice_gain[1]==1);
     jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,31.0/63);jv_text(e,"aaaa",LG_RU);jv_note_on(e,0,60,100,0,1);
     for(int k=1;k<=32;++k)assert(fabsf(e->unison_voice_gain[k]-low)<1e-6f);
     jv_control(e,JV_CTRL_UNISON,0);jv_render(e,samples);
     for(int k=1;k<=32;++k)assert(fabsf(e->unison_voice_gain[k]-low)<1e-6f);
     jv_note_on(e,0,64,100,0,2);
     assert(e->unison_voice_gain[1]==1 && fabsf(e->unison_voice_gain[65]-low)<1e-6f);
     jv_control(e,JV_CTRL_UNISON,1);jv_render(e,samples);assert(e->unison_voice_gain[1]==1);}
    // Eight default layers sum in power. The attenuation plateaus at -12 dB.
    jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_text(e,"aaaa",LG_EN);jv_note_on(e,0,60,100,0,1);
    assert(jv_active(e)==8 && fabsf(e->unison_voice_gain[1]-1.f/sqrtf(8.f))<1e-6f);
    {float samples[JV_BLOCK];jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,1);
     jv_text(e,"aaaa",LG_EN);jv_note_on(e,0,60,100,0,1);assert(jv_active(e)==64);
     for(int k=1;k<=64;++k)assert(fabsf(e->unison_voice_gain[k]-powf(10.f,-12.f/20))<1e-6f);
     jv_render(e,samples);for(int i=0;i<JV_BLOCK;++i)assert(isfinite(samples[i]));}
    {jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,1);jv_control(e,JV_CTRL_UNISON2,1);jv_text(e,"a a",LG_EN);
     jv_note_on(e,0,60,100,0,1);assert(jv_active(e)==64);
     jv_note_on(e,0,64,100,0,2);assert(jv_active(e)==64);
     int first=0,second=0;for(int k=1;k<=64;++k){first+=trk[k].voice.gate && trk[k].voice.note==60;second+=trk[k].voice.gate && trk[k].voice.note==64;}
     assert(first==32 && second==32);}
    for(int on=0;on<2;++on)for(int ext=0;ext<2;++ext)for(int squash=0;squash<2;++squash)
        unison_toggle_continuity(on,ext,squash);
    {float samples[JV_BLOCK];jv_reset(e);jv_render(e,samples);assert(!e->squash_active);
     jv_control(e,JV_CTRL_SQUASH,.5);jv_render(e,samples);assert(e->squash_active);
     jv_control(e,JV_CTRL_SQUASH,0);jv_render(e,samples);assert(!e->squash_active);}
    // Sub adds a layer for 1–3, then replaces up to eight layers, always
    // preserving the MIDI note for note-off and sustain of the whole stack.
    { const int counts[]={1,2,3,4,5,6,32};
      for(unsigned j=0;j<sizeof counts/sizeof *counts;++j){int count=counts[j],sub_count=count<4 ? 1:(count/2<8 ? count/2:8);
        int total=count+(count<4);jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,(count-1)/63.0);jv_control(e,JV_CTRL_SUB,1);
        jv_text(e,"aaaa",LG_RU);jv_sustain(e,0,1);jv_note_on(e,0,60,100,0,1);assert(jv_active(e)==total);
        int subs=0;for(int k=1;k<=total;++k){assert(trk[k].voice.note==60);subs+=e->octave_offset[k]==-12;}
        assert(subs==sub_count);if(count==2)assert(e->pan_position[3]==0);
        if(count==4 || count==6 || count==32){int lp=0,ln=0,rp=0,rn=0;for(int k=1;k<=total;++k){
            if(e->pan_position[k]<0){lp+=e->formant_offset16[k]>0;ln+=e->formant_offset16[k]<0;}
            if(e->pan_position[k]>0){rp+=e->formant_offset16[k]>0;rn+=e->formant_offset16[k]<0;}}
            assert(lp && ln && rp && rn);}
        jv_note_off(e,0,60,1);for(int k=1;k<=total;++k)assert(trk[k].voice.gate);
        jv_sustain(e,0,0);for(int k=1;k<=total;++k)assert(!trk[k].voice.gate);
      }
      jv_reset(e);jv_control(e,JV_CTRL_SUB,1);jv_text(e,"aaaa",LG_RU);jv_note_on(e,0,60,100,0,1);assert(jv_active(e)==1 && e->octave_offset[1]==0);
      jv_reset(e);jv_control(e,JV_CTRL_VOICES,31.0/63);jv_text(e,"aaaa",LG_RU);
      for(int k=0;k<32;++k)jv_note_on(e,0,48+k,100,k>0,100+k);
      assert(jv_active(e)==32);float samples[JV_BLOCK];for(int k=0;k<8;++k){jv_render(e,samples);for(int i=0;i<JV_BLOCK;++i)assert(isfinite(samples[i]));}
      for(int k=0;k<32;++k)jv_note_off(e,0,48+k,100+k);
      for(int k=1;k<NTRK;++k)assert(!trk[k].voice.gate);
    }
    held_vowel(e,"i",i);held_vowel(e,"y",y);held_vowel(e,"eh",eh);held_vowel(e,"e",ee);
    const phon_t *iy=jv_phon(LG_RU,PH_UH),*ev=jv_phon(LG_RU,PH_E);
    int yTargets[]={iy->f1,iy->f2,iy->f3},eTargets[]={ev->f1,ev->f2,ev->f3};
    assert(y[0]>i[0] && y[1]+450<i[1] && y[2]<i[2]);
    assert(ee[0]<eh[0] && ee[1]>eh[1]+180 && ee[2]>eh[2]);
    for(int j=0;j<3;++j){assert(abs(y[j]-yTargets[j])<yTargets[j]/20);assert(abs(ee[j]-eTargets[j])<eTargets[j]/20);}
    // Smear changes an already held U into A; returning to centre restores U.
    int u[3];held_vowel(e,"u",u);jv_control(e,JV_CTRL_SMEAR,2.0/3);
    float out[JV_BLOCK];for(int k=0;k<200;++k)jv_render(e,out);
    const sing_t *s=sing_view(&trk[1]);const phon_t *a=jv_phon(LG_RU,PH_A);int aTargets[]={a->f1,a->f2,a->f3};
    for(int j=0;j<3;++j)assert(abs(s->f[j]-aTargets[j])<aTargets[j]/20);
    jv_control(e,JV_CTRL_SMEAR,.5);for(int k=0;k<200;++k)jv_render(e,out);
    for(int j=0;j<3;++j)assert(s->f[j]==u[j]);
    assert(trk[1].voice.note==60);
    // Slower Phoneme Glide moves less far in the first few blocks.
    held_vowel(e,"u",u);jv_control(e,JV_CTRL_SMEAR,2.0/3);for(int k=0;k<5;++k)jv_render(e,out);int normal=sing_view(&trk[1])->f[0];
    held_vowel(e,"u",u);jv_control(e,JV_CTRL_PHONEME_GLIDE,0);jv_control(e,JV_CTRL_SMEAR,2.0/3);for(int k=0;k<5;++k)jv_render(e,out);
    assert(sing_view(&trk[1])->f[0]<normal && sing_view(&trk[1])->f[0]>=u[0]);
    held_vowel(e,"u",u);jv_control(e,JV_CTRL_PHONEME_GLIDE,1);jv_control(e,JV_CTRL_SMEAR,2.0/3);for(int k=0;k<5;++k)jv_render(e,out);
    assert(sing_view(&trk[1])->f[0]>normal);
    russian_word_readings();
    {sing_t soft={0};soft.np=2;soft.nu=1;soft.ph[0]=PH_RU_L;soft.ph[1]=PH_AE;sy_cx=0;
     phoneme_clock_enter(&soft,LG_RU);unsigned before_ya=soft.tb;
     soft.ph[1]=PH_E;phoneme_clock_enter(&soft,LG_RU);assert(before_ya>0 && before_ya<soft.tb);}
    assert(jv_phon(LG_RU,PH_RU_P)->f2==2100 && jv_phon(LG_RU,PH_P)->f2==PHON[PH_P].f2);
    const phon_t *soft_a=jv_phon(LG_RU,PH_AE);
    assert(soft_a->f1>750 && soft_a->f2<1550);
    assert(PHON[PH_RU_L].f2>PHON[PH_L].f2 && PHON[PH_RU_S].ff>PHON[PH_S].ff);
    // The transition from soft P into YA must be more palatal than hard P-A,
    // while preserving the same YA phoneme used after soft L.
    {int onset[2]={0,0};
        for(int soft=0;soft<2;++soft){jv_reset(e);jv_text(e,soft ? "pyat'":"pat'",LG_RU);
            jv_note_on(e,0,60,100,0,1);int vowel=0;
            for(int k=0;k<200;++k){jv_render(e,out);const sing_t *p=sing_view(&trk[1]);int ph=sing_phon(p);
                if(ph==(soft ? PH_RU_P:PH_P) && p->st==1 && p->f[1]>onset[soft])onset[soft]=p->f[1];
                if(ph==(soft ? PH_AE:PH_A))vowel=1;}
            assert(vowel);}
        assert(onset[0]>0 && onset[1]>onset[0]+400);}
    for(int lang=LG_ES;lang<LG_N;++lang){bare_sound(e,lang,"s",0);bare_sound(e,lang,"g",1);}
    bare_sound(e,LG_RU,"sh",0);bare_sound(e,LG_RU,"m",0);bare_sound(e,LG_RU,"l'",0);
    // "sounds": keep the original word path and the timed n-d-z coda audible;
    // after z, the articulation must go to silence rather than another vowel.
    jv_reset(e);jv_control(e,JV_CTRL_BUZZ,1);jv_text(e,"sounds",LG_EN);jv_note_on(e,0,60,100,0,1);
    int saw_n=0,saw_d=0,saw_z=0,ended=0;double end_energy=0;
    for(int k=0;k<700;++k){if(k==250)jv_note_off(e,0,60,1);jv_render(e,out);
        const sing_t *word=sing_view(&trk[1]);int phon=sing_phon(word);assert(!word->jv_consonant_unit);
        if(k>250 && phon==PH_N)saw_n=1;
        if(k>250 && phon==PH_D){saw_d=1;assert(trk[1].voice.env_out>12000);}
        if(k>250 && phon==PH_Z){saw_z=1;assert(trk[1].voice.env_out>12000);}
        if(saw_z && phon==PH_SIL)ended=1;
        if(ended){assert(phon==PH_SIL);if(k>500)for(int j=0;j<JV_BLOCK;++j)end_energy+=out[j]*out[j];}
    }
    assert(saw_n && saw_d && saw_z && ended && end_energy<1e-5);
    // Releasing during the initial consonant with minimum Release must still
    // reach the ending; the final voiced consonant must not disappear either.
    for(int word=0;word<2;++word){
        jv_reset(e);jv_control(e,JV_CTRL_RELEASE,0);jv_text(e,word ? "al":"sounds",word ? LG_RU:LG_EN);
        jv_note_on(e,0,60,100,0,1);for(int k=0;k<3;++k)jv_render(e,out);jv_note_off(e,0,60,1);
        int heard=0;for(int k=0;k<700;++k){jv_render(e,out);const sing_t *p=sing_view(&trk[1]);
            if((word ? sing_phon(p)==PH_L:sing_phon(p)==PH_Z) && trk[1].voice.env_out>100)heard=1;}
        assert(heard && !jv_active(e));
    }
    // The next independent voice must start at its own S, not repeat -nds.
    jv_reset(e);jv_text(e,"sounds",LG_EN);jv_note_on(e,0,60,100,0,1);
    for(int k=0;k<100;++k)jv_render(e,out);jv_note_off(e,0,60,1);jv_note_on(e,0,62,100,0,2);
    const sing_t *next_word=sing_view(&trk[2]);assert(next_word->np==6 && next_word->ph[0]==PH_S);
    // Russian R and R' produce ongoing repeated closures rather than one tap.
    for(int soft=0;soft<2;++soft){jv_reset(e);jv_text(e,soft?"r'":"r",LG_RU);jv_note_on(e,0,60,100,0,1);int low=32767,high=0;
        for(int k=0;k<160;++k){jv_render(e,out);int gain=sing_view(&trk[1])->gv;if(gain<low)low=gain;if(gain>high)high=gain;}assert(high>20000 && low<high/2);}
    // Newspeak: exactly four notes for m-a-m-a, in every language mode.
    for(int lang=LG_ES;lang<LG_N;++lang){
        jv_reset(e);uint32_t ns=0;unsigned count=sy_word(lang,"mama",4,codes,&ns);assert(count==4 && ns==2);
        jv_control(e,JV_CTRL_NEWSPEAK,1);count=sy_word(lang,"mama",4,codes,&ns);assert(count==4 && ns==4);
        jv_text(e,"mama",lang);for(int note=0;note<4;++note){jv_note_on(e,0,60,100,0,note);assert(jv_position(e)==(unsigned)note+1);assert(sing_view(&trk[note+1])->np==1);}
    }
    // Mono replacement continues the outgoing waveform in a short fade.
    for(int external=0;external<2;++external)for(int unison=0;unison<2;++unison){
        jv_reset(e);jv_control(e,JV_CTRL_MONO,1);jv_control(e,JV_CTRL_UNISON,unison);jv_control(e,JV_CTRL_EXT_INPUT,external);jv_control(e,JV_CTRL_BUZZ,1);jv_control(e,JV_CTRL_BREATH,0);jv_text(e,"aaaa",LG_RU);
        float in[JV_BLOCK],zero[JV_BLOCK]={0},left[JV_BLOCK],right[JV_BLOCK];
        for(int j=0;j<JV_BLOCK;++j)in[j]=.1f*sinf(j*.17f);
        jv_note_on(e,0,60,100,0,1);for(int k=0;k<30;++k)jv_render_input(e,in,zero,left,right);
        for(int note=0;note<4;++note){float l=left[JV_BLOCK-1],r=right[JV_BLOCK-1],delta=0;for(int j=1;j<JV_BLOCK;++j){delta=fmaxf(delta,fabsf(left[j]-left[j-1]));delta=fmaxf(delta,fabsf(right[j]-right[j-1]));}jv_note_on(e,0,62+note,100,0,2+note);jv_render_input(e,in,zero,left,right);
            assert(fabsf(left[0]-l)<delta*4+.001f && fabsf(right[0]-r)<delta*4+.001f);assert(jv_active(e)==(unison && !external?8:1));}
        for(int k=0;k<4;++k)jv_render_input(e,in,zero,left,right);assert(e->declick_remaining==0);for(int k=33;k<NTRK;++k)assert(!trk[k].voice.active);
    }
    // Unison also replaces sounding voices when its voice pool is full.
    for(int external=0;external<2;++external)for(int count=2;count<=8;count+=6)for(int released=0;released<2;++released){
        jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,(count-1)/63.0);jv_control(e,JV_CTRL_IMAGE,.8);jv_control(e,JV_CTRL_EXT_INPUT,external);
        jv_text(e,"aaaa",LG_RU);float in[JV_BLOCK],zero[JV_BLOCK]={0},left[JV_BLOCK],right[JV_BLOCK];
        for(int j=0;j<JV_BLOCK;++j)in[j]=.1f*sinf(j*.17f);
        jv_note_on(e,0,60,100,0,1);for(int k=0;k<30;++k)jv_render_input(e,in,zero,left,right);
        if(released){jv_note_off(e,0,60,1);jv_render_input(e,in,zero,left,right);}
        float l=left[JV_BLOCK-1],r=right[JV_BLOCK-1],delta=0;for(int j=1;j<JV_BLOCK;++j){delta=fmaxf(delta,fabsf(left[j]-left[j-1]));delta=fmaxf(delta,fabsf(right[j]-right[j-1]));}jv_note_on(e,0,62,100,0,2);jv_render_input(e,in,zero,left,right);
        assert(fabsf(left[0]-l)<delta*4+.001f && fabsf(right[0]-r)<delta*4+.001f);
        assert(e->tail_frames[65]>0 && trk[65].voice.active);
        for(int k=0;k<4;++k)jv_render_input(e,in,zero,left,right);assert(e->declick_remaining==0);for(int k=33;k<NTRK;++k)assert(!trk[k].voice.active);
    }
    // Short Release still lets a final Russian lateral articulate.
    jv_reset(e);jv_control(e,JV_CTRL_RELEASE,0);jv_text(e,"al",LG_RU);jv_note_on(e,0,60,100,0,1);for(int k=0;k<100;++k)jv_render(e,out);
    jv_note_off(e,0,60,1);for(int k=0;k<10;++k)jv_render(e,out);assert(jv_active(e)==1 && sing_phon(sing_view(&trk[1]))==PH_L);
    for(int k=0;k<100;++k)jv_render(e,out);assert(jv_active(e)==0);
    // Polyphonic glide maps the nearest previous chord tones independently.
    jv_reset(e);jv_control(e,JV_CTRL_GLIDE,sqrt(.1));jv_text(e,"aaaa",LG_RU);
    jv_note_on(e,0,60,100,0,1);jv_note_on(e,0,67,100,1,2);
    for(int k=0;k<20;++k)jv_render(e,out);
    jv_note_off(e,0,60,1);jv_note_off(e,0,67,2);
    jv_note_on(e,0,62,100,0,3);jv_note_on(e,0,69,100,1,4);
    assert(e->glide_from[3]==60 && e->glide_from[4]==67);
    for(int k=0;k<345;++k)jv_render(e,out);
    assert(e->glide_now[3]>60.9 && e->glide_now[3]<61.1 && e->glide_now[4]>67.9 && e->glide_now[4]<68.1);
    for(int k=0;k<350;++k)jv_render(e,out);
    assert(e->glide_now[3]==62 && e->glide_now[4]==69);
    // Mono and Unison start from the previous pitch, including release tails.
    for(int mode=0;mode<2;++mode){jv_reset(e);jv_control(e,JV_CTRL_GLIDE,sqrt(.1));jv_control(e,mode ? JV_CTRL_UNISON:JV_CTRL_MONO,1);
        if(mode)jv_control(e,JV_CTRL_VOICES,2.0/63);jv_text(e,"aaaa",LG_RU);jv_note_on(e,0,60,100,0,1);
        for(int k=0;k<20;++k)jv_render(e,out);jv_note_off(e,0,60,1);jv_note_on(e,0,64,100,0,2);
        for(int k=1;k<=(mode ? 3:1);++k)assert(e->glide_from[k]==60);
    }
    jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,2.0/63);jv_control(e,JV_CTRL_GLIDE,sqrt(.1));jv_control(e,JV_CTRL_SWARM,1);
    jv_text(e,"aaaa",LG_RU);jv_note_on(e,0,60,100,0,1);for(int k=0;k<20;++k)jv_render(e,out);
    jv_note_on(e,0,64,100,0,2);
    assert(e->glide_from[1]==60 && e->glide_from[2]==60 && e->glide_from[3]==60);
    assert(e->glide_duration[1]==FS/4 && e->glide_duration[2]==FS && e->glide_duration[3]==FS*4);
    // Both pairs chord voices; directional modes use the last played note.
    for(int dir=0;dir<3;++dir){jv_reset(e);jv_control(e,JV_CTRL_GLIDE,sqrt(.1));jv_control(e,JV_CTRL_GLIDE_DIRECTION,dir/2.0);jv_text(e,"aaaa",LG_RU);
        jv_note_on(e,0,60,100,0,1);jv_note_on(e,0,67,100,1,2);for(int k=0;k<10;++k)jv_render(e,out);
        jv_note_off(e,0,60,1);jv_note_off(e,0,67,2);
        jv_note_on(e,0,62,100,0,3);jv_note_on(e,0,64,100,1,4);
        if(!dir){assert(e->glide_from[3]==60 && e->glide_from[4]==67);}
        else {assert(e->glide_from[3]==67 && e->glide_from[4]==62);}
        assert((e->glide_duration[3]>0)==(dir!=1));assert((e->glide_duration[4]>0)==(dir!=2));
    }
    // External input has one voice even with 32-voice unison and sustain.
    // CHORDS red retriggers the syllable; blue continues the phoneme and envelope.
    for(int mode=0;mode<3;++mode)for(int unison=0;unison<2;++unison){
        jv_reset(e);jv_control(e,JV_CTRL_UNISON,unison);jv_control(e,JV_CTRL_VOICES,31.0/63);jv_control(e,JV_CTRL_EXT_INPUT,1);
        jv_control(e,JV_CTRL_CHORDS,mode*.5);jv_text(e,"mama",LG_EN);jv_sustain(e,0,1);
        jv_note_on(e,0,60,100,0,1);assert(jv_active(e)==1);
        float l[JV_BLOCK],r[JV_BLOCK],in[JV_BLOCK];for(int i=0;i<JV_BLOCK;++i)in[i]=.04f*sinf(i*.17f);
        for(int b=0;b<150;++b)jv_render_input(e,in,in,l,r);
        assert(sing_phon(&sing[1])==PH_AE);unsigned pos=jv_position(e);
        int env=e->envelope[1],frame=e->onset_frames[1];uint32_t phase=trk[1].voice.history.phase;
        jv_note_on(e,0,64,100,0,2);assert(jv_active(e)==1 && trk[1].voice.note==64);
        if(mode==2){assert(sing_phon(&sing[1])==PH_AE && jv_position(e)==pos);
            assert(e->envelope[1]==env && e->onset_frames[1]==frame && trk[1].voice.history.phase==phase);
            assert(!trk[65].voice.active);}
        if(mode==1){assert(sing_phon(&sing[1])==PH_M && jv_position(e)==pos && e->envelope[1]==0);}
        if(mode==0)assert(jv_position(e)>pos);
        jv_note_off(e,0,64,2);assert(jv_active(e)==1 && trk[1].voice.gate && trk[1].voice.note==60);
        jv_note_off(e,0,60,1);assert(trk[1].voice.gate && !e->key_down[1]);
        jv_sustain(e,0,0);assert(!trk[1].voice.gate);
    }
    // Switching to external while a unison sounds collapses it to one voice;
    // switching back preserves the stored unison and count settings.
    {jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,31.0/63);jv_text(e,"aaaa",LG_EN);
     jv_note_on(e,0,60,100,0,1);assert(jv_active(e)==32);jv_control(e,JV_CTRL_EXT_INPUT,1);
     assert(jv_active(e)==1 && e->controls[JV_CTRL_UNISON]==1 && e->controls[JV_CTRL_VOICES]==31.0/63);
     jv_control(e,JV_CTRL_VOICES,0);assert(jv_active(e)==1);jv_control(e,JV_CTRL_VOICES,31.0/63);
     jv_note_off(e,0,60,1);jv_control(e,JV_CTRL_EXT_INPUT,0);jv_note_on(e,0,64,100,0,2);assert(jv_active(e)==32);}
    {jv_reset(e);jv_text(e,"a a a",LG_EN);jv_note_on(e,0,60,100,0,1);jv_note_on(e,0,62,100,0,2);
     jv_note_on(e,0,64,100,0,3);assert(jv_active(e)==3);jv_control(e,JV_CTRL_EXT_INPUT,1);
     assert(jv_active(e)==1 && trk[1].voice.note==64 && e->ids[1]==3);
     jv_control(e,JV_CTRL_VOICES,0);jv_control(e,JV_CTRL_EXT_INPUT,0);jv_control(e,JV_CTRL_VOICES,0);assert(jv_active(e)==1);
     jv_note_off(e,0,64,3);assert(!trk[1].voice.gate);}
    // Repeated same-pitch keys without IDs release oldest first; a different
    // channel cannot release the current external voice or its sustain.
    {jv_reset(e);jv_control(e,JV_CTRL_EXT_INPUT,1);jv_control(e,JV_CTRL_CHORDS,1);jv_text(e,"aaaa",LG_EN);
     jv_note_on(e,0,60,100,0,-1);jv_note_on(e,0,60,100,0,-1);
     uint32_t latest=trk[1].voice.age;jv_note_off(e,0,60,-1);assert(trk[1].voice.gate && trk[1].voice.age==latest);
     jv_note_on(e,1,64,100,0,3);jv_sustain(e,1,1);jv_note_off(e,0,60,-1);assert(trk[1].voice.note==64);
     jv_note_off(e,1,64,3);assert(trk[1].voice.gate && !e->key_down[1]);
     jv_sustain(e,0,0);assert(trk[1].voice.gate);jv_sustain(e,1,0);assert(!trk[1].voice.gate);}
    // Eight sustained retriggers of a coherent carrier must not accumulate.
    for(int unison=0;unison<2;++unison){
     jv_reset(e);jv_control(e,JV_CTRL_UNISON,unison);jv_control(e,JV_CTRL_VOICES,31.0/63);jv_control(e,JV_CTRL_EXT_INPUT,1);jv_control(e,JV_CTRL_BUZZ,1);jv_control(e,JV_CTRL_BREATH,0);
     jv_text(e,"a a a a a a a a",LG_EN);jv_sustain(e,0,1);float in[JV_BLOCK],inR[JV_BLOCK],l[JV_BLOCK],r[JV_BLOCK];
     double firstRms=0;int sample=0;
     for(int n=0;n<8;++n){jv_note_on(e,0,60,100,0,n);double energy=0,rightEnergy=0;
      for(int b=0;b<180;++b){for(int i=0;i<JV_BLOCK;++i){in[i]=.5f*sinf(6.2831853f*220*(sample++)/FS);inR[i]=in[i]*.37f;}
       jv_render_input(e,in,inR,l,r);if(b>=140)for(int i=0;i<JV_BLOCK;++i){energy+=l[i]*l[i];rightEnergy+=r[i]*r[i];}}
      double rms=sqrt(energy/(40*JV_BLOCK));assert(rms>0 && rightEnergy>0 && rightEnergy<energy*.2);
      if(n==0)firstRms=rms;else assert(rms<firstRms*1.15 && rms>firstRms*.85);
      assert(jv_active(e)==1);jv_note_off(e,0,60,n);}}
    // Sustain is channel-specific, releases only lifted keys, and handles
    // repeated notes with no MIDI note ID independently.
    jv_reset(e);jv_text(e,"aaaa",LG_RU);jv_sustain(e,0,1);
    jv_note_on(e,0,60,100,0,-1);jv_note_on(e,0,60,100,1,-1);jv_note_on(e,1,64,100,1,3);
    jv_note_off(e,0,60,-1);jv_note_off(e,1,64,3);
    assert(trk[1].voice.gate && !e->key_down[1]);
    assert(trk[2].voice.gate && e->key_down[2]);assert(!trk[3].voice.gate);
    jv_sustain(e,0,0);assert(!trk[1].voice.gate && trk[2].voice.gate);
    jv_note_off(e,0,60,-1);assert(!trk[2].voice.gate);
    // All layers of a unison note are held and released together.
    /* Choir release timing is independent and bounded, including sustain. */
    jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,7.0/63);jv_control(e,JV_CTRL_CHOIR,1);jv_text(e,"aaaa",LG_RU);
    jv_sustain(e,0,1);jv_note_on(e,0,60,100,0,101);jv_note_off(e,0,60,101);
    for(int k=1;k<=8;++k)assert(trk[k].voice.gate && !e->choir_release_blocks[k]);
    jv_sustain(e,0,0);assert(!trk[1].voice.gate);
    {int delayed=0,different=0;unsigned previous=0;
     for(int k=2;k<=8;++k){unsigned d=e->choir_release_blocks[k];assert(d<=137);if(d){++delayed;if(previous && previous!=d)different=1;previous=d;}}
     assert(delayed>=3 && different);}
    for(int n=0;n<138;++n)jv_render(e,out);
    for(int k=1;k<=8;++k)assert(!trk[k].voice.gate && !e->choir_release_blocks[k]);
    jv_reset(e);jv_control(e,JV_CTRL_CHOIR,1);jv_text(e,"aaaa",LG_RU);jv_note_on(e,0,60,100,0,102);jv_note_off(e,0,60,102);
    assert(!trk[1].voice.gate && !e->choir_release_blocks[1]);
    /* A fast melody gets the same text and layer budget with or without Choir. */
    for(int choir=0;choir<=1;++choir){
        jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,1);jv_control(e,JV_CTRL_CHORDS,.5);jv_control(e,JV_CTRL_CHOIR,choir);jv_control(e,JV_CTRL_UNISON3,1);
        jv_text(e,"a i u e",LG_RU);
        jv_note_on(e,0,60,100,0,50);
        for(int block=0;block<12;++block)jv_render(e,out);
        assert(jv_chords_joining(e));
        jv_note_on(e,0,64,100,0,51); /* Real overlap still repeats syllable one. */
        assert(jv_position(e)==1);
        jv_note_off(e,0,60,50);jv_note_off(e,0,64,51);
        for(int note=0;note<3;++note){
            assert(!jv_chords_joining(e));
            jv_note_on(e,0,67+note,100,0,52+note);
            assert(jv_position(e)==(unsigned)(2+note));
            for(int k=1;k<=JV_MAX_VOICES;++k)
                assert(trk[k].voice.active && e->key_down[k] && trk[k].voice.note==67+note);
            assert(!e->choir[1].initialized); /* This note has an immediate first layer. */
            if(choir){int pending=0;for(int k=JV_MAX_VOICES+1;k<NTRK;++k)
                pending+=trk[k].voice.active && trk[k].voice.gate && e->choir_release_blocks[k]>0;
                assert(pending>0);}
            for(int block=0;block<12;++block)jv_render(e,out);
            jv_note_off(e,0,67+note,52+note);
        }
        for(int block=0;block<2000 && jv_active(e);++block)jv_render(e,out);
        assert(jv_active(e)==0);
    }
    jv_reset(e);jv_control(e,JV_CTRL_UNISON,1);jv_control(e,JV_CTRL_VOICES,2.0/63);jv_text(e,"aaaa",LG_RU);jv_sustain(e,0,1);
    jv_note_on(e,0,60,100,0,4);jv_note_off(e,0,60,4);
    for(int k=1;k<=3;++k)assert(trk[k].voice.gate && !e->key_down[k]);
    jv_sustain(e,0,0);for(int k=1;k<=3;++k)assert(!trk[k].voice.gate);
    jv_sustain(e,0,1);jv_panic(e);assert(!e->sustain[0] && jv_active(e)==0);
    jv_destroy(e);puts("PASS: phonetics, consonants, Slur and polyphonic Glide");
}
