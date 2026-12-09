/* SPDX-License-Identifier: GPL-3.0-only
 * Musical Votrax models for Stimmverk's fixed-rate, per-voice renderer.
 * Hardware sources and the limits of each reconstruction are in UPSTREAM.md. */

#include "ChipEdge.h"

typedef struct { float y1, y2; } vtrx_history;
typedef struct { float a, b, c; } vtrx_pole;
typedef struct { float hz, width; vtrx_pole pole; } vtrx_pole_cache;
typedef struct {
    chip_edge_state edge;
    vtrx_pole_cache pole_cache[7];
    vtrx_history history[6], nasal_history;
    float hz[6], destination[6], step[6], voice_gain, noise_gain, tilt, tilt2, radiation, noise_lp;
    float coupling, injection, pulse_remainder, tract_aspiration, t_release;
    float wire_amount, wire_low, wire_band, wire_hf_z1, wire_hf_z2;
    float hf_clip_residual[2];
    uint32_t rng;
    int phone, elapsed;
    uint8_t limit_sibilant, attack_blocks, compact_t_release, dorsal_frication, noise_phone;
} vtrx_vs6_voice;

typedef struct {
    float hz[6], width[6], voiced, frication, injection, nasal, transition, tract_aspiration;
} vtrx_target;

/* Shared Adjust controls. Square the knob travel and smooth automation over 15 ms. */
static int vtrx_bleed_ramp(float *previous, float *amount, float *step, int count, unsigned frames)
{
    int active = 0;
    const float response = 1 - expf(-(float)frames / (.015f * FS));
    for (int j = 0; j < count; ++j) {
        float target = (float)jv_control_values[j == 0 ? JV_CTRL_WIRE : JV_CTRL_TICK];
        target *= target;
        amount[j] = previous[j];
        float end = amount[j] + (target - amount[j]) * response;
        if (fabsf(target - end) < 1.e-7f) end = target;
        step[j] = (end - amount[j]) / frames;
        previous[j] = end;
        active |= amount[j] != 0 || end != 0;
    }
    return active;
}

static vtrx_pole vtrx_resonator(float hz, float width)
{
    const float radians = 6.28318530718f / FS;
    float radius = expf(-.5f * radians * width);
    float b = 2 * radius * cosf(hz * radians);
    vtrx_pole p = {1 - b + radius * radius, b, -radius * radius};
    return p;
}

static inline vtrx_pole vtrx_cached_pole(vtrx_pole_cache *cache,float hz,float width)
{
    if(cache->hz!=hz || cache->width!=width) {
        cache->hz=hz;
        cache->width=width;
        cache->pole=vtrx_resonator(hz,width);
    }
    return cache->pole;
}

static inline float vtrx_filter(vtrx_history *s, vtrx_pole p, float in)
{
    float y = p.a * in + p.b * s->y1 + p.c * s->y2;
    s->y2 = s->y1;
    s->y1 = y;
    return y;
}

/* Carrier, Divide and OSC GAIN act on the internal oscillator before the tract. */
static inline float vtrx_musical_carrier(float source, uint32_t phase, uint32_t increment,
                                         const glottal_pulse *glottis, const jv_divide_levels *divide)
{
    int32_t original = (int32_t)(source * 32768.f);
    int32_t shaped = jv_carrier_wave(original, phase, increment);
    shaped = jv_mix_divide(shaped, phase, increment, divide, glottal_divide_source, glottis);
    if (shaped != original) source += (shaped-original) / 32768.f;
    return source * (jv_osc_gain_q15 * (1.f/32768));
}

#include "Sc01.h"

typedef struct {
    int profile;
    union { vtrx_vs6_voice vs6; sc01_voice sc01; };
} vtrx_voice;

static inline float vtrx_closure_pulse(vtrx_vs6_voice *s, uint32_t phase, uint32_t increment)
{
    /* Distribute the closure impulse over the samples either side of the
     * phase wrap. Its period mean is increment / 2^32. */
    float impulse = s->pulse_remainder;
    s->pulse_remainder = 0;
    if (phase < increment) {
        float fraction = (float)phase / (float)increment;
        impulse += fraction;
        s->pulse_remainder = 1 - fraction;
    }
    return impulse;
}

/* The estimated codes describe a settled phone. Keep the reader's motion
 * around that target, including coarticulation and the Smear control. */
static void vtrx_vs6_locus(vtrx_target *t, const sing_t *s, const phon_t *p, int f1, int f2, int f3)
{
    int c1 = f1 + (int)roundf((s->f[0] - p->f1) / 48.f);
    int c2 = f2 + (int)roundf((s->f[1] - p->f2) / 112.f);
    int c3 = f3 + (int)roundf((s->f[2] - p->f3) / 125.f);
    t->hz[0] = 264 + 38.4f * clamp(c1, 0, 15);
    t->hz[1] = 650 + 112 * clamp(c2, 0, 15);
    t->hz[2] = 1967 + 66.25f * clamp(c3, 0, 15);
}

static void vtrx_vs6_targets(vtrx_vs6_voice *state, int phone, const sing_t *s, vtrx_target *t)
{
    const phon_t *p = jv_phon(s->jv_word_lang, phone);
    const lex_layer *layer = &lexicon[s->lexeme].voice[JV_VTRX_VT06];
    /* US3908085A, Fig. 2: three moving poles, two fixed poles, nasal
     * coupling and separately shaped frication injected at F2 and F5.
     * The control voltages are estimated on a four-bit target grid. */
    /* Calibrate the output frequency per grid step against the noise
     * recording. F1 and F3 travel less than the input vowel targets. */
    t->hz[0] = 264 + 38.4f * roundf((s->f[0]-200) / 48.f);
    t->hz[1] = 650 + 112 * roundf((s->f[1]-650) / 112.f);
    t->hz[2] = 1967 + 66.25f * roundf((s->f[2]-1400) / 125.f);
    /* Project the reader's German and Russian loci directly onto the VS-6
     * grid. Its ordinary vowel scaling compresses the hard/soft R contrast. */
    const phon_t *rhotic = jv_chip_rhotic(s,phone);
    if (rhotic) {
        t->hz[0] = 264 + 38.4f * roundf((rhotic->f1-264) / 38.4f);
        t->hz[1] = 650 + 112 * roundf((rhotic->f2-650) / 112.f);
        t->hz[2] = 1967 + 66.25f * roundf((rhotic->f3-1967) / 66.25f);
    }
    t->transition = .05f;
    if (layer->vs6_locus.phone && phone == layer->vs6_locus.phone) {
        vtrx_vs6_locus(t, s, p, layer->vs6_locus.f1, layer->vs6_locus.f2, layer->vs6_locus.f3);
        if (layer->vs6_locus.glide_ms && s->i && ph_vowel(s->ph[s->i - 1]))
            t->transition = (1000.f * CTL / FS) / layer->vs6_locus.glide_ms;
    } else if (phone == PH_K) vtrx_vs6_locus(t, s, p, 1, 11, 3);
    else if (s->jv_word_lang == LG_DE && phone == PH_A) vtrx_vs6_locus(t, s, p, 12, 5, 5);
    else if (s->jv_word_lang == LG_DE && phone == PH_L) vtrx_vs6_locus(t, s, p, 6, 3, 10);
    else if (s->jv_word_lang == LG_EN && phone == PH_E && s->i + 1u < s->np && s->ph[s->i + 1] == PH_IH)
        vtrx_vs6_locus(t, s, p, 6, 11, 7);
    else if (s->jv_word_lang == LG_EN && phone == PH_IH && s->i && s->ph[s->i - 1] == PH_E &&
             !vs6_prerhotic_i3(s))
        vtrx_vs6_locus(t, s, p, 2, 13, 9);
    t->hz[3] = 3400; t->hz[4] = 4250;
    t->width[0] = 65; t->width[1] = 150; t->width[2] = 260;
    t->width[3] = 720; t->width[4] = 940;
    /* Labiodental turbulence is diffuse. Lingual fricatives retain the
     * front-cavity resonance from the articulation. */
    int labiodental = phone == PH_F || phone == PH_V || phone == PH_RU_F || phone == PH_RU_V;
    t->hz[5] = labiodental ? fminf(s->ff, 2450) : fmaxf(500, s->ff);
    t->width[5] = labiodental ? 1000 : 600;
    t->nasal = p->cls == PC_NAS ? .65f : 0;
    t->voiced = s->gv / 32768.f;
    /* Limit sibilant flow at both injection points. Keep the same law on
     * the release into a vowel, until the next consonant excites noise. */
    static const uint8_t sibilant[PH_COUNT] = {
        [PH_S]=1, [PH_Z]=1, [PH_SH]=1, [PH_ZH]=1, [PH_CH]=1, [PH_J]=1,
        [PH_TS]=1, [PH_RU_S]=1, [PH_RU_Z]=1, [PH_RU_SHCH]=1
    };
    if (!state->elapsed && (p->cls == PC_FRI || p->cls == PC_AFF || p->cls == PC_PLO)) {
        state->limit_sibilant = sibilant[phone];
        state->dorsal_frication = phone == PH_X || phone == PH_RU_X;
        state->noise_phone = (uint8_t)phone;
    }
    if (p->cls == PC_ASP) {
        state->dorsal_frication = 0;
        state->noise_phone = (uint8_t)phone;
    }
    /* On VT06 let the reader release Z's voice with the note. Shifting
     * the three moving poles by 1, 4 and 5 grid steps brings the periodic
     * excitation into the hiss band. Limit each to its four-bit range. */
    if (phone == PH_Z) {
        t->hz[0] = fminf(264.f + 15 * 38.4f, t->hz[0] + 38.4f);
        t->hz[1] = fminf(650.f + 15 * 112.f, t->hz[1] + 4 * 112.f);
        t->hz[2] = fminf(1967.f + 15 * 66.25f, t->hz[2] + 5 * 66.25f);
    } else if (s->cdon && (phone == PH_Z || phone == PH_ZH || phone == PH_RU_Z))
        t->voiced *= .12f;
    /* Front sibilants excite the final cavity more directly than SCH.
     * Limit the noise resonator to the VS-6 front cavity's range. */
    float front = state->limit_sibilant ? fminf(1, fmaxf(0, (s->ff - 3300) / 2500.f)) : 0;
    t->injection = .13f - .045f * front;
    if (state->limit_sibilant) t->hz[5] = fminf(t->hz[5], 4750);
    float turbulence = s->gf;
    if (state->limit_sibilant && s->gf) turbulence = 800.f * tanhf(turbulence / 800.f);
    /* Dorsal fricatives have a diffuse breath component at the glottis
     * and turbulence at the constriction. Keep that routing through the
     * release while the articulation's two envelopes die away. */
    if (state->dorsal_frication) {
        t->tract_aspiration = s->ga / 32768.f;
        t->frication = 2 * turbulence / 32768.f;
    } else {
        t->frication = fminf(1, (2 * turbulence + s->ga) / 32768.f);
    }
    /* S uses the full front-cavity bandwidth. */
    if (phone == PH_Z) {
        t->width[5] = 450.f;
        t->frication *= .75f; /* compensate the narrower noise resonance */
    }
    /* In meinedam.wav the F in Kraft peaks around 2.3 kHz and both SCH
     * around 2.7 kHz. Move F3 by three VS-6 grid steps either way. The
     * existing noise pole also limits the upper shoulder of labiodental F. */
    if (phone == PH_F || phone == PH_SH) {
        if (phone == PH_F) {
            t->hz[2] = fmaxf(1967.f, t->hz[2] - 3 * 66.25f);
            t->hz[5] = fminf(t->hz[5], 2250.f);
            t->width[5] = 550.f;
        } else {
            t->hz[2] = fminf(1967.f + 15 * 66.25f, t->hz[2] + 3 * 66.25f);
        }
        t->frication *= .90f; /* preserve the level against the neighbouring vowel */
    }
    if (layer->noise_limit_hz && phone == layer->noise_phone)
        t->hz[5] = fminf(t->hz[5],layer->noise_limit_hz);
    /* The tract and noise band can move while the stop is still closed
     * (US3908085A, Figs. 1–2). Keep the same routing through the noise tail. */
    if (state->noise_phone == PH_K) {
        t->hz[5] = 2100;
        t->width[5] = 800;
        t->injection = .075f;
    }
    /* A released stop vents the remaining pressure in a short burst. */
    if (p->cls == PC_PLO) {
        /* A coronal voiced release excites the front cavity strongly.
         * Labial bursts need more airflow to remain intelligible. */
        float limit = s->cdon ? .072f : p->av && p->place == PL_ALV ? .050f : .21f;
        if (phone == PH_K && s->st)
            limit = s->st == 1 ? (s->cdon ? .42f : .65f) : .15f;
        t->frication = limit * tanhf(t->frication / limit);
    }
    /* Charge the T burst once at release. In the two takes of "radioactive"
     * the noise decays during aspiration and faster into the vowel. */
    if (phone == PH_T && s->st &&
        !jv_en_weak_t(s->jv_word_lang, s, phone)) {
        if (state->elapsed && state->t_release > 0) {
            t->frication = state->t_release * (state->compact_t_release ? .865f : .9714f);
        } else {
            state->compact_t_release = vs6_nonfinal_t(s, phone);
            if (state->compact_t_release) t->frication *= .7f;
        }
        state->t_release = t->frication;
    } else if (p->cls == PC_VOW && state->t_release > 0) {
        t->frication = state->t_release * (state->compact_t_release ? .865f : .9528f); /* 10 or 30 ms */
        state->t_release = t->frication > .0001f ? t->frication : 0;
        /* Return the noise pole to the reader as the burst falls below -30 dB.
         * In "radioactive" it is back at rest before the final V opens. */
        float burst_hz = jv_phon(s->jv_word_lang, PH_T)->ff * 50.f;
        t->hz[5] += fminf(1, 32 * t->frication) * (burst_hz - t->hz[5]);
    } else {
        state->t_release = 0;
    }
    if (phone == PH_SIL || !s->np) t->voiced = t->frication = t->tract_aspiration = 0;
}

static void vtrx_vs6_render(vtrx_vs6_voice *state, int profile, int cold, const voice_slot *track, voice_t *v,
                        const sing_t *s, const vmod_t *m, const float *carrier, float *out)
{
    const int hf = profile == JV_VTRX_VT06HF;
    int phone = sing_phon(s);
    if (cold) {
        uint32_t seed = v->age ^ v->history.phase ^ 0x892bc17du;
        state->rng = seed ? seed : 1;
        state->phone = -1;
        state->injection = .13f;
    }
    if (s->repeat_onset && s->i<s->np && s->native[s->i].entry==REPEAT_VS6) {
        state->attack_blocks=0;
        state->elapsed=0;
    }
    if (state->phone != phone) {
        state->elapsed = 0;
        state->phone = phone;
    }
    vtrx_target t = {{500, 1500, 2500, 3400, 4250, 3100}, {85, 100, 150, 260, 370, 480}};
    vtrx_vs6_targets(state, phone, s, &t);
    /* Ease both VS-6 excitation sources in once at voice startup. The
     * existing sample-rate gain smoothers interpolate these block targets.
     * A silent stop closure can precede the first excitation by many blocks. */
    enum { vs6_attack_blocks = 20 }; /* 29 ms at 44.1 kHz / 64 frames */
    if (state->attack_blocks < vs6_attack_blocks &&
        (state->attack_blocks || t.voiced > 0 || t.frication > 0 || t.tract_aspiration > 0)) {
        float drive = .70f + .30f * state->attack_blocks / vs6_attack_blocks;
        t.voiced *= drive;
        t.frication *= drive;
        t.tract_aspiration *= drive;
        ++state->attack_blocks;
    }
    if (state->elapsed < FS) ++state->elapsed;
    uint32_t formant_ratio = jv_fmt_adjust(fmt_ratio(track->settings.shift * 16 + jv_formant_offset16 +
                                                    jv_formant_follow_offset(m->pitch16 - 60 * 16)));
    float scale = formant_ratio / 65536.f;
    float bandwidth = fmt_ratio((64 - track->settings.resonance) * 4) / 65536.f;
    float slew = jv_chip_slew_rate();
    vtrx_pole poles[6];
    for (int j = 0; j < 6; ++j) {
        float hz = t.hz[j] * scale;
        if (j < 5) hz *= jv_zerfall_scale(65536,j) / 65536.f;
        if (j < 3) hz *= jv_choir_formant_scale(65536,j) / 65536.f;
        if (j == 5)
            hz *= jv_hiss_ratio_q16 / 65536.f;
        hz = fminf(FS * .43f, fmaxf(80, hz));
        if (!state->hz[j]) state->hz[j] = hz;
        if (state->destination[j] != hz) {
            state->destination[j] = hz;
            state->step[j] = fabsf(hz - state->hz[j]) * (j < 3 ? t.transition : .05f);
        }
        float distance = hz - state->hz[j];
        float step = state->step[j] * slew;
        state->hz[j] += copysignf(fminf(fabsf(distance), step), distance);
        float width = fmaxf(45, t.width[j] * bandwidth);
        poles[j] = vtrx_cached_pole(&state->pole_cache[j],state->hz[j], width);
        /* The noise pole has unity DC gain and a resonant gain of roughly
         * frequency / bandwidth. Keep diffuse dorsal noise from gaining that
         * extra factor before injection into the moving formants. */
        if (j == 5 && state->dorsal_frication)
            t.frication *= fminf(1, width / state->hz[j]);
    }
    float cycle_step = m->inc * (1.f / 4294967296.f);
    /* For the K release, normalize the band-pass response of the existing
     * frication pole at its moving centre frequency. */
    float bandpass_gain = 0;
    if (state->noise_phone == PH_K)
        bandpass_gain = .5f / sinf(6.28318530718f * state->hz[5] / FS);
    float closure_drive = 0;
    vtrx_pole nasal_pole = vtrx_cached_pole(&state->pole_cache[6],fminf(FS * .43f, fmaxf(80, 270 * scale)), 480 * bandwidth);
    if (!carrier) closure_drive = .63095734f / sqrtf(fmaxf(.0005f, cycle_step)); /* -4 dB carrier calibration. */
    float noise_rate = state->limit_sibilant ? .015f * slew : .015f;
    /* The reader's D burst can peak just inside the following R or vowel.
     * Ease the noise gain through both sides of that boundary. */
    int after_d = s->i > 0 && s->i < s->np && s->ph[s->i - 1] == PH_D &&
                  (phone == PH_RT || ph_vowel(phone));
    int soften_d = (phone == PH_D && s->st) || after_d;
    float noise_gain_rate = soften_d ? .0028f : noise_rate; /* 8 ms at the native rate */
    /* One-pole source filters at the native rate. HF extends the glottal
     * bandwidth and retains a 20 Hz DC block for pulse and turbulence. */
    /* Open the vocal spectral contour (US3908085A, Fig. 2) on Z. */
    const float pulse_lp = hf ? .82f : (phone == PH_Z ? .36f : .09f);
    const float pulse_dc = hf ? .0028455f : .012f;
    const float noise_dc = hf ? .0028455f : .12f;
    int breath = track->settings.breath;
    float tonal_gain = jv_breath_voicing(breath) / 32767.f;
    float wire_amount, wire_step;
    int wire_active = vtrx_bleed_ramp(&state->wire_amount, &wire_amount, &wire_step, 1, CTL);
    if (!wire_active)
        state->wire_low = state->wire_band = state->wire_hf_z1 = state->wire_hf_z2 = 0;
    /* Match internal noise headroom to the oscillator's new nominal drive.
     * The external route retains its original input and output levels. */
    const float noise_scale = carrier ? 1.f : .50118723f;
    float aspiration = .36f * breath / 127.f;
    float tract_aspiration = state->tract_aspiration;
    float aspiration_step = (t.tract_aspiration - tract_aspiration) / CTL;
    state->tract_aspiration = t.tract_aspiration;
    int buzz = fmt_buzz(track->settings.buzz, v, m);
    const int grain_active = jv_grain_active();
    const int dry_carrier = jv_carrier_dry(m->divide);
    jv_divide_state *divide_phase = jv_control_values ? jv_divide : NULL;
    chip_edge_block edge = chip_edge_prepare(&state->edge, track, v, m, s, buzz, CTL);
    /* The closure impulse has unit area. Its fundamental scales with
     * cycles/sample times the calibrated closure drive. */
    float soft_level = 4 * cycle_step * closure_drive;
    uint32_t phase = v->history.phase;
    for (int i = 0; i < CTL; ++i) {
        uint32_t increment = chip_edge_increment(&state->edge, &edge, phase, m->inc, carrier != NULL);
        phase += increment;
        uint32_t bits = state->rng;
        bits ^= bits << 13; bits ^= bits >> 17; bits ^= bits << 5;
        state->rng = bits;
        int32_t grain_noise = (int32_t)(bits >> 16) - 32768;
        if (grain_active) grain_noise = jv_grain_noise(grain_noise);
        float white = (grain_noise / 32768.f) * noise_scale;
        state->voice_gain += .014f * (t.voiced - state->voice_gain);
        state->noise_gain += noise_gain_rate * (t.frication - state->noise_gain);
        state->noise_lp += noise_dc * (white - state->noise_lp);
        float noise = (white - state->noise_lp) * state->noise_gain;
        float source;
        if (carrier && hf) source = isfinite(carrier[i]) ? carrier[i] * (jv_external_scale / 32768.f) : 0;
        else if (carrier) source = jv_excitation(carrier[i],32767,jv_external_scale) / 32768.f;
        else {
            /* Fixed charge and return times leave the low-register harmonics
             * available to excite the tract as MIDI pitch bends. */
            float pulse = vtrx_closure_pulse(state, phase, increment);
            state->tilt += pulse_lp * (pulse - state->tilt);
            state->tilt2 += pulse_dc * (state->tilt - state->tilt2);
            source = (state->tilt - state->tilt2) * closure_drive;
            if (edge.active) source = chip_edge_pulse(&edge, source, soft_level, phase, increment);
            if (dry_carrier) {
                if (divide_phase) jv_track_divide_phase(divide_phase, phase);
                source *= jv_osc_gain_q15 * (1.f/32768);
            } else source = vtrx_musical_carrier(source, phase, increment, &edge.glottis, m->divide);
            source = chip_edge_source(&state->edge, &edge, source);
        }
        float breath_noise = aspiration * white;
        if (edge.active && phase >= edge.glottis.closure) breath_noise *= 1 - .5f * edge.mix;
        float x = (source * tonal_gain + breath_noise) * state->voice_gain;
        x += tract_aspiration * white;
        tract_aspiration += aspiration_step;
        if (m->release_drive) { x *= m->release_drive[i]; noise *= m->release_drive[i]; }
        float delayed = state->history[5].y2;
        float shaped = vtrx_filter(&state->history[5], poles[5], noise);
        if (bandpass_gain) shaped = (shaped - delayed) * bandpass_gain;
        float nasal = vtrx_filter(&state->nasal_history, nasal_pole, x);
        state->coupling += .006f * (t.nasal - state->coupling);
        x += state->coupling * (nasal - x);
        x = vtrx_filter(&state->history[0],poles[0],x);
        state->injection += noise_rate * (t.injection - state->injection);
        x = vtrx_filter(&state->history[1],poles[1],x + state->injection * shaped);
        x = vtrx_filter(&state->history[2],poles[2],x);
        x = vtrx_filter(&state->history[3],poles[3],x);
        x = vtrx_filter(&state->history[4],poles[4],x + .21f * shaped);
        float radiated = x - state->radiation;
        state->radiation = x;
        float y = .19f * x + .36f * radiated;
        if (wire_active) {
            wire_amount += wire_step;
            /* The pickup also carries a little of the same Breath noise. */
            float pickup = source * tonal_gain + .125f * breath_noise;
            state->wire_low += .19f * (pickup - state->wire_low);
            state->wire_band += .66f * (pickup - state->wire_low - state->wire_band);
            float wire = state->wire_band;
            if (hf) {
                /* Only the pickup is band-limited ahead of the +48 dB HF shelves.
                 * Two-pole Butterworth at 1.6 kHz, native rate 44100 Hz. */
                float low = .01115315f * wire + state->wire_hf_z1;
                state->wire_hf_z1 = .02230631f * wire + 1.67982181f * low + state->wire_hf_z2;
                state->wire_hf_z2 = .01115315f * wire - .72443443f * low;
                wire = low;
            }
            float tap = .12f * wire_amount * wire * state->voice_gain;
            y += tap * (m->release_drive ? m->release_drive[i] : 1);
        }
        y = chip_edge_output(&state->edge, &edge, y);
        if (hf) out[i] = y * amp_at(m,i) * 8192.f;
        else out[i] = (int32_t)((y / (1 + fabsf(y))) * amp_at(m,i) * 8192.f);
    }
    v->history.phase = phase;
}

static void vtrx_render(vtrx_voice *state, int profile, const sc01_command *command, const voice_slot *track,
                        voice_t *v, const sing_t *s, const vmod_t *m, const float *carrier, float *out)
{
    int cold = state->profile != profile;
    if (cold) {
        memset(state, 0, sizeof *state);
        state->profile = profile;
    }
    if (profile == JV_VTRX_SV01)
        sc01_render(&state->sc01, command, cold, track, v, s, m, carrier, out);
    else
        vtrx_vs6_render(&state->vs6, profile, cold, track, v, s, m, carrier, out);
}
