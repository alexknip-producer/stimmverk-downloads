/* SPDX-License-Identifier: GPL-3.0-only
 * Original SC-01 ROM controls. Digital timing and F2 noise injection follow
 * MAME's votrax.cpp, copyright Olivier Galibert. The original BSD notice
 * is in LICENSES/BSD-3-Clause-MAME-Votrax.txt. See vst3/UPSTREAM.md.
 * The musical pitch input and tract controls belong to Stimmverk. */
#pragma once

enum { SC01_CLOCK = 720000 / 36, SC01_PA0 = 0x03, SC01_PA1 = 0x3e, SC01_STOP = 0x3f };
typedef struct {
    uint8_t va, fa, fc, f1, f2, f2q, f3;
} sc01_levels;

typedef struct {
    uint32_t id, samples; /* zero samples uses the ROM duration */
    uint8_t code, inflection, repeat_index;
} sc01_command;

typedef struct {
    sc01_command command;
    sc01_levels current, latched;
    uint32_t audio_clock;
    uint16_t noise, divider, tick_length, slow_clock;
    uint8_t ticks, fast_clock, pitch, feedback, closure, attenuation;
    uint8_t tract_f1, tract_f2, tract_f3, voice_target;
} sc01_chip;

static uint8_t sc01_interpolate(uint8_t current, uint8_t target)
{
    return current - (current >> 3) + 2 * target;
}

static void sc01_latch(sc01_chip *c)
{
    const sc01_levels *r = &c->current;
    c->latched = (sc01_levels){r->va >> 4, r->fa >> 4, r->fc >> 4, r->f1 >> 4,
                               r->f2 >> 3, r->f2q >> 4, r->f3 >> 4};
}

static void sc01_start_voice(sc01_chip *c, uint8_t code, int voiced_onset, uint32_t seed)
{
    /* Vowels and manually articulated rhotics begin with voice drive. */
    const sc01_phone *r = &sc01_rom[code];
    c->current = (sc01_levels){voiced_onset ? r->va << 4 : 0, 0, r->fc << 4, r->f1 << 4,
                               r->f2 << 4, r->f2q << 4, r->f3 << 4};
    sc01_latch(c);
    c->slow_clock = 8 * 256; /* first slow update at chip tick 40 */
    c->noise = (seed ^ (seed >> 15)) & 0x7fff;
    c->feedback = 1 ^ (((c->noise >> 14) ^ (c->noise >> 13)) & 1);
}

static unsigned sc01_tick_length(unsigned code)
{
    const sc01_phone *rows = jv_sc01_rows();
    return rows ? 4u * rows[code].duration + 1u : 0u;
}

static void sc01_begin(sc01_chip *c, sc01_command command)
{
    const sc01_phone *r = &sc01_rom[command.code];
    c->command = command;
    c->tract_f1 = r->f1;
    c->tract_f2 = r->f2;
    c->tract_f3 = r->f3;
    c->voice_target = r->va;
    c->ticks = 0;
    c->divider = 0;
    c->tick_length = sc01_tick_length(command.code);
    if (command.samples) {
        /* A scheduled short phone must reach its own VD and CLD before the
         * next strobe. Long and held phones keep the native clock. */
        unsigned unit = (uint32_t)(((uint64_t)command.samples * SC01_CLOCK + 8 * FS) / (16 * FS));
        if (unit < c->tick_length) c->tick_length = unit ? unit : 1;
    }
    if (!r->cld) c->closure = r->closure;
}

static inline void sc01_tick(sc01_chip *c, uint16_t slow_step, unsigned pitch_period)
{
    const sc01_phone *r = &sc01_rom[c->command.code];
    if (c->ticks < 16 && ++c->divider == c->tick_length) {
        c->divider = 0;
        if (++c->ticks == r->cld) c->closure = r->closure;
    }
    if (++c->fast_clock == 16) {
        c->fast_clock = 0;
        if (c->ticks >= r->vd) c->current.fa = sc01_interpolate(c->current.fa, r->fa);
        if (c->ticks >= r->cld) c->current.va = sc01_interpolate(c->current.va, c->voice_target);
    }
    c->slow_clock += slow_step;
    if (c->slow_clock >= 48 * 256) {
        c->slow_clock -= 48 * 256;
        int pause = c->command.code == SC01_PA0 || c->command.code == SC01_PA1;
        if (!pause || !(c->latched.fa || c->latched.va)) {
            c->current.fc = sc01_interpolate(c->current.fc, r->fc);
            c->current.f1 = sc01_interpolate(c->current.f1, c->tract_f1);
            c->current.f2 = sc01_interpolate(c->current.f2, c->tract_f2);
            c->current.f2q = sc01_interpolate(c->current.f2q, r->f2q);
            c->current.f3 = sc01_interpolate(c->current.f3, c->tract_f3);
        }
    }
    if (!c->closure && (c->latched.fa || c->latched.va)) c->attenuation = 0;
    else if (c->attenuation < 28) ++c->attenuation;

    unsigned next = (unsigned)c->pitch + 1;
    c->pitch = next >= pitch_period ? 0 : (uint8_t)next;
    if ((c->pitch & 0xf9) == 8) sc01_latch(c);

    unsigned input = c->feedback && c->noise != 0x7fff;
    c->noise = ((c->noise << 1) | input) & 0x7fff;
    c->feedback = 1 ^ (((c->noise >> 14) ^ (c->noise >> 13)) & 1);
}

typedef struct { float b0, b1, a1; } sc01_shelf;
typedef struct {
    vtrx_pole_cache pole_cache[6];
    sc01_chip chip;
    chip_edge_state edge;
    vtrx_history tract[4], hiss[2];
    float injection_in, injection_out, noise_dc, radiation, lisp;
    float opening, tongue_gain, dorsal_air;
    uint8_t split_noise;
} sc01_voice;

typedef struct {
    vtrx_pole tract[4], hiss[2];
    sc01_shelf injection;
} sc01_filters;

typedef struct {
    float scale[4], bandwidth, hiss_ratio, hiss_gain;
    int smear_vowel, language;
} sc01_tract_controls;

static float sc01_capacitance(unsigned bits, const uint16_t *caps, unsigned count)
{
    float sum = 0;
    for (unsigned i = 0; i < count; ++i)
        if (bits & (1u << i)) sum += caps[i];
    return sum;
}

static sc01_shelf sc01_injection(unsigned f2, unsigned q, float frequency_scale)
{
    /* Noise enters a separate arm of F2. Its analog transfer is
     * (k0 + s*C2b)/(k1 + s*C2b), with unity high-frequency gain. */
    static const uint16_t q_caps[] = {1390, 2965, 5875, 11297};
    static const uint16_t f2_caps[] = {833, 1663, 3164, 6327, 12654};
    float c2t = 829 + sc01_capacitance(q, q_caps, 4);
    float c3 = 2352 + sc01_capacitance(f2, f2_caps, 5);
    float k0 = SC01_CLOCK * frequency_scale * c2t;
    float k1 = SC01_CLOCK * frequency_scale * (c2t + 29154 * c3 / c2t);
    float m = 2.f * FS * 38180;
    return (sc01_shelf){(k0 + m)/(k1 + m), (k0 - m)/(k1 + m), (m - k1)/(k1 + m)};
}

static void sc01_set_filters(sc01_filters *f,vtrx_pole_cache cache[6], const sc01_levels *r, const sc01_tract_controls *a)
{
    unsigned lo = r->f2 >> 1, hi = lo < 15 ? lo + 1 : lo;
    int32_t hz[4] = {vtrx_f1[r->f1], vtrx_f2[lo], vtrx_f3[r->f3], 3500};
    if (r->f2 & 1) hz[1] = (hz[1] + vtrx_f2[hi]) / 2;
    float f2 = (float)hz[1];
    if (a->smear_vowel) jv_smear(a->language, hz);
    float width[4] = {85, 190 - 8 * r->f2q, 150, 260};
    for (int i = 0; i < 4; ++i) {
        float centre = fminf(FS * .43f, fmaxf(80, hz[i] * a->scale[i]));
        float bw = fmaxf(45, width[i] * a->bandwidth);
        f->tract[i] = vtrx_cached_pole(&cache[i],centre, bw);
        if (a->hiss_ratio != 1 && i >= 2)
            f->hiss[i-2] = vtrx_cached_pole(&cache[4+i-2],fminf(FS * .43f, fmaxf(80, centre * a->hiss_ratio)), bw);
    }
    f->injection = sc01_injection(r->f2, r->f2q, a->scale[1] * (hz[1] / f2) * a->hiss_ratio);
}

static unsigned sc01_tract_codes(const sc01_levels *r)
{
    return r->f1 | (r->f2 << 4) | (r->f2q << 9) | (r->f3 << 13);
}

static uint8_t sc01_nearest(const unsigned short hz[16], int target)
{
    unsigned i = 0;
    while (i < 15 && hz[i] + hz[i+1] < 2 * target) ++i;
    return (uint8_t)i;
}

static int sc01_english_affricate(unsigned lang, unsigned phone)
{
    return lang==LG_EN && (phone==PH_CH || phone==PH_J);
}

static uint8_t sc01_affricate_stop(unsigned phone)
{
    return sc01_map[phone==PH_CH ? PH_T : PH_D];
}

static uint8_t sc01_write_for(const sing_t *s, unsigned phone, unsigned stage)
{
    if (s->i<s->np && s->ph[s->i]==phone) {
        native_span span=s->native[s->i];
        if (sc01_is_port_write(span) || span.entry==REPEAT_SC01) return span.first;
        if (!span.entry && span.count==JV_VTRX_SV01)
            return jv_chip_stop_release(phone,stage) ? SC01_PA0 : span.first;
    }
    if (!stage && sc01_english_affricate(s->jv_word_lang,phone))
        return sc01_affricate_stop(phone);
    return jv_chip_stop_release(phone,stage) ? SC01_PA0 : sc01_map[phone];
}

static void sc01_render(sc01_voice *v, const sc01_command *command, int cold, const voice_slot *track,
                        voice_t *voice, const sing_t *s, const vmod_t *m, const float *carrier, float *out)
{
    sc01_chip *c = &v->chip;
    unsigned phone = sing_phon(s);
    const phon_t *rhotic = jv_chip_rhotic(s,phone);
    int strobe = cold || (command && (command->id != c->command.id || command->code != c->command.code ||
                                       command->repeat_index != c->command.repeat_index));
    if (cold) {
        sc01_command initial = command ? *command : (sc01_command){0, 0, SC01_STOP};
        int voiced_onset = ph_vowel(phone) || rhotic;
        sc01_start_voice(c, initial.code, voiced_onset, voice->age ^ voice->history.phase ^ 0x892bc17du);
        sc01_begin(c, initial);
        v->opening = voiced_onset ? 1 : 0;
        v->tongue_gain = 1;
    } else if (strobe) {
        sc01_begin(c, *command);
    } else if (command) {
        c->command.inflection = command->inflection; /* I1/I2 are separate from STB. */
    }
    if (strobe && c->command.code == sc01_map[phone]) {
        const phon_t *locus = jv_ru_chip_profile(s,phone);
        if (locus && (phone==PH_L || phone==PH_RU_L)) c->voice_target=locus->av>>4;
        if (!locus) locus = phone == PH_EN_AE_BACK ? &PHON[phone] : rhotic;
        if (locus) {
            c->tract_f1 = sc01_nearest(vtrx_f1,locus->f1);
            c->tract_f2 = sc01_nearest(vtrx_f2,locus->f2);
            c->tract_f3 = sc01_nearest(vtrx_f3,locus->f3);
            if (cold) {
                c->current.f1 = c->tract_f1 << 4;
                c->current.f2 = c->tract_f2 << 4;
                c->current.f3 = c->tract_f3 << 4;
                sc01_latch(c);
            }
        }
    }
    float tongue = v->tongue_gain, air = v->dorsal_air;
    v->tongue_gain = rhotic ? s->gv / 32768.f : 1;
    /* Back ch/kh has turbulence at the glottis as well as at the
     * constriction. Excite this chip's tract with its own shift register. */
    v->dorsal_air = ((phone == PH_X || phone == PH_RU_X) && c->command.code == sc01_map[phone])
                    ? .25f * s->ga / 32768.f : 0;
    float tongue_step = (v->tongue_gain - tongue) / CTL, air_step = (v->dorsal_air - air) / CTL;
    float lisp = (float)jv_control_values[JV_CTRL_HISS];
    if (cold) v->lisp = lisp;
    v->lisp += .15f * (lisp - v->lisp);
    if (lisp == .5f && fabsf(v->lisp - .5f) < .000001f) v->lisp = .5f;
    sc01_tract_controls a;
    a.hiss_ratio = v->lisp == .5f ? 1 : exp2f(2*v->lisp - 1);
    a.hiss_gain = a.hiss_ratio == 1 ? 1 : powf(a.hiss_ratio, a.hiss_ratio < 1 ? -1.7f : -1.2f);
    if (v->split_noise && a.hiss_ratio == 1) {
        /* At equal poles the sum of the two filter histories is exactly
         * the state of the mixed signal. Retire the extra pair at centre. */
        for (int i = 0; i < 2; ++i) {
            v->tract[i+2].y1 += v->hiss[i].y1;
            v->tract[i+2].y2 += v->hiss[i].y2;
            v->hiss[i] = (vtrx_history){0};
        }
    }
    v->split_noise = a.hiss_ratio != 1;
    a.language = s->jv_word_lang;
    a.smear_vowel = ph_vowel(sing_phon(s)) && jv_control_values[JV_CTRL_SMEAR] != .5;
    a.bandwidth = fmt_ratio((64 - track->settings.resonance) * 4) / 65536.f;
    float scale = jv_fmt_adjust(fmt_ratio(track->settings.shift * 16 + jv_formant_offset16 +
                                jv_formant_follow_offset(m->pitch16 - 60 * 16))) / 65536.f;
    for (int i = 0; i < 4; ++i) {
        a.scale[i] = scale * (jv_zerfall_scale(65536,i) / 65536.f);
        if (i < 3) a.scale[i] *= jv_choir_formant_scale(65536,i) / 65536.f;
    }
    uint16_t slow_step = (uint16_t)lroundf(256 * jv_chip_slew_rate());
    /* Four hardware inflections span 130+2*F1 to 226+2*F1 ticks. Latch
     * the control DACs on this native clock even on sub-bass notes. The
     * glottal ladder and frication gate share the exact played phase. */
    float f1_ticks = 2 * c->latched.f1;
    uint32_t increment = m->inc;
    if (c->command.inflection) {
        /* The four SC-01 periods differ by 32 chip ticks. Apply their ratio
         * to the played note, with inflection zero at the MIDI pitch. */
        double low_period = 226 + f1_ticks;
        increment = (uint32_t)fmin(2147483647., increment * low_period /
                                   (low_period - 32 * c->command.inflection));
    }
    double period = ((4294967296.0 / FS) * SC01_CLOCK) / (increment ? increment : 1);
    unsigned pitch_period = (unsigned)lround(fmax(130 + f1_ticks, fmin(226 + f1_ticks, period)));
    int breath = track->settings.breath;
    float tonal_gain = jv_breath_voicing(breath) / 32767.f;
    float aspiration = .36f * breath / 127.f;
    float clarity = (float)jv_control_values[JV_CTRL_ARTIC];
    uint32_t phase = voice->history.phase;
    int buzz = fmt_buzz(track->settings.buzz, voice, m);
    const int grain_active = jv_grain_active();
    const int dry_carrier = jv_carrier_dry(m->divide);
    jv_divide_state *divide_phase = jv_control_values ? jv_divide : NULL;
    chip_edge_block edge = chip_edge_prepare(&v->edge, track, voice, m, s, buzz, CTL);
    sc01_filters filters;
    unsigned codes = sc01_tract_codes(&c->latched);
    sc01_set_filters(&filters,v->pole_cache, &c->latched, &a);
    for (int i = 0; i < CTL; ++i) {
        uint32_t step = chip_edge_increment(&v->edge, &edge, phase, increment, carrier != NULL);
        phase += step;
        unsigned glottal_tick = (unsigned)(((uint64_t)phase * pitch_period) >> 32);
        c->audio_clock += SC01_CLOCK;
        if (c->audio_clock >= FS) {
            c->audio_clock -= FS;
            sc01_tick(c, slow_step, pitch_period);
            unsigned now = sc01_tract_codes(&c->latched);
            if (codes != now) {
                sc01_set_filters(&filters,v->pole_cache, &c->latched, &a);
                codes = now;
            }
        }
        /* Both taps use one clocked bit and one Grain envelope. Breath
         * remains fully unvoiced at maximum; only frication is pitch-gated. */
        float grain = (grain_active ? jv_grain_noise(32767) : 32767) / 32768.f;
        float white = c->feedback ? grain : -grain;
        float gated = (glottal_tick & 0x40) ? white : -grain;
        float fa = c->latched.fa / 15.f;
        /* Trim the top of the frication DAC range by about 2 dB. Lower
         * drives such as F and H retain their contrast to S and Z. */
        float noise = gated * (fa * (1.f - .20f * fa)) * clarity;
        v->noise_dc += .12f * (noise - v->noise_dc);
        noise -= v->noise_dc;
        float source;
        if (carrier) source = jv_excitation(carrier[i], 32767, jv_external_scale) / 32768.f;
        else {
            static const float ladder[9] = {0,-4.f/7,1,6.f/7,5.f/7,4.f/7,3.f/7,2.f/7,1.f/7};
            unsigned slot = glottal_tick >> 3;
            source = slot < 9 ? ladder[slot] : 0;
            if (edge.active) source = chip_edge_pulse(&edge, source, 1, phase, step);
            if (dry_carrier) {
                if (divide_phase) jv_track_divide_phase(divide_phase, phase);
                source *= jv_osc_gain_q15 * (1.f/32768);
            } else source = vtrx_musical_carrier(source, phase, step, &edge.glottis, m->divide);
            source = chip_edge_source(&v->edge, &edge, source);
        }
        tongue += tongue_step;
        air += air_step;
        float breath_noise = aspiration * white;
        if (edge.active && phase >= edge.glottis.closure) breath_noise *= 1 - .5f * edge.mix;
        float voiced = (source * tonal_gain + breath_noise) * (c->latched.va / 15.f) * tongue
                     + air * white;
        if (m->release_drive) { voiced *= m->release_drive[i]; noise *= m->release_drive[i]; }
        float x = vtrx_filter(&v->tract[0], filters.tract[0], voiced);
        x = vtrx_filter(&v->tract[1], filters.tract[1], x);
        float early = .19f * (c->latched.fc / 15.f) * noise;
        sc01_shelf h = filters.injection;
        float injected = h.b0 * early + h.b1 * v->injection_in + h.a1 * v->injection_out;
        v->injection_in = early;
        v->injection_out = injected;
        float late = .24f * (1.f - c->latched.fc / 20.f) * noise;
        if (v->split_noise) {
            x = vtrx_filter(&v->tract[2], filters.tract[2], x);
            x = vtrx_filter(&v->tract[3], filters.tract[3], x);
            float hiss = vtrx_filter(&v->hiss[0], filters.hiss[0], injected);
            x += a.hiss_gain * vtrx_filter(&v->hiss[1], filters.hiss[1], hiss + late);
        } else {
            x = vtrx_filter(&v->tract[2], filters.tract[2], x + injected);
            x = vtrx_filter(&v->tract[3], filters.tract[3], x + late);
        }
        /* Differentiate the continuous tract pressure. Differentiating the
         * output switch turned a D/B reopening into a one-sample impulse. */
        float y = 1.6f * (x - v->radiation);
        v->radiation = x;
        float opening = (7 - (c->attenuation >> 2)) / 7.f;
        float delta = opening - v->opening;
        v->opening = fabsf(delta) < .00001f ? opening : v->opening + .035f * delta;
        y = chip_edge_output(&v->edge, &edge, y) * v->opening;
        out[i] = (int32_t)((y / (1 + fabsf(y))) * amp_at(m,i) * 8192.f);
    }
    voice->history.phase = phase;
}
