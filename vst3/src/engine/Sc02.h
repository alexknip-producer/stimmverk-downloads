/* SPDX-License-Identifier: GPL-3.0-only
 * Stimmverk SSI-263A voice. ROM, prototype wiring and production-card
 * observations have separate provenance in vst3/UPSTREAM.md. */
#pragma once
#include "Sc02Rom.h"

enum { SC02_XCK = 1015625, SC02_FF = 0xe7, SC02_RATE = 8, SC02_ART = 7, SC02_AMP = 12 };
#define SC02_FILTER_HZ ((float)SC02_XCK / (2 * (256 - SC02_FF)))

enum { SC02_F1, SC02_F2, SC02_Q, SC02_F34, SC02_VA, SC02_FA, SC02_FIELDS };
typedef struct {
    uint8_t value, target, span, error;
} sc02_dac;
typedef struct {
    float i1, i2;
} sc02_history;
typedef struct {
    float a1, a2, a3;
} sc02_pole;
typedef struct { float hz, width; sc02_pole pole; } sc02_pole_cache;
typedef struct {
    uint32_t id, samples;
    uint8_t code, native, quick_attack;
} sc02_command;
typedef struct {
    uint32_t bits;
    float clock;
    uint8_t force_count;
} sc02_noise_source;

typedef struct {
    sc02_command command;
    chip_edge_state edge;
    sc02_dac field[SC02_FIELDS];
    sc02_pole_cache pole_cache[6];
    sc02_history tract[5];
    sc02_history sibilant_cavity;
    uint32_t elapsed, duration;
    sc02_noise_source frication;
    float colour_amount[2], wire_low, wire_band;
    float art_clock, amp_clock, counter_clock, noise_dc, previous_noise, late_low, out_dc;
    float voice_level, noise_level, early_mix, tongue_gain, sibilant_mix;
    uint8_t flags, voice_phase, noise_phase, pw2, pw3, early, amp_count, initialized;
    uint8_t coloured_noise_code, t_noise, article_frication, d_release, ru_tract;
    float last_output_gain, gate_edge, gate_mean, gate_smooth, burst_level, coda_s_burst;
} sc02_voice;

/* The transition counters distribute the required integer steps over 16 edges. */
static void sc02_set_dac(sc02_dac *d, unsigned target)
{
    d->target = (uint8_t)target;
    d->span = (uint8_t)abs((int)target - d->value);
    /* The signed accumulator starts at eight. A falling target steps on
     * a borrow, so an exact half-step rounds towards the higher code. */
    d->error = target < d->value ? 7 : 8;
}
static inline void sc02_step(sc02_dac *d)
{
    if (d->value != d->target) {
        d->error += d->span;
        if (d->error >= 16) {
            d->error -= 16;
            d->value += d->value < d->target ? 1 : -1;
        }
    }
}

static void sc02_strobe(sc02_voice *v, sc02_command command, const uint8_t row[8], unsigned nominal,
                        uint32_t seed)
{
    static const uint8_t slots[SC02_FIELDS] = {0, 1, 2, 3, 5, 6};
    int cold = !v->initialized;
    if (cold) {
        memset(v, 0, sizeof *v);
        v->initialized = 1;
        v->frication = (sc02_noise_source){(seed & 0x3ffffu) | 1u, 0, 15};
        v->early = 1; /* provisional power-on state of U20 */
        v->early_mix = 1;
        v->tongue_gain = 1;
    }
    v->command = command;
    v->coda_s_burst = 0;
    v->d_release = 0;
    v->duration = command.samples && command.samples < nominal ? command.samples : nominal;
    v->elapsed = 0;
    v->flags = row[2] & 15;
    v->voice_phase = (row[0] & 1) ? 2 : 6;
    v->noise_phase = (row[1] & 1) ? 2 : 6;
    /* Keep the noise colour through its decay into the next vowel. */
    if (row[6] >> 4) {
        v->article_frication = 0;
        v->t_noise = command.code == SC02_T;
        if (v->t_noise) v->burst_level = 1;
        int coloured = command.code == SC02_S || command.code == SC02_Z ||
                       command.code == SC02_TH || v->t_noise;
        v->coloured_noise_code = coloured ? command.code : 0;
    }
    for (int j = 0; j < SC02_FIELDS; ++j) {
        unsigned target = row[slots[j]] >> 4;
        if (cold && j < SC02_VA)
            v->field[j].value = (uint8_t)target;
        sc02_set_dac(&v->field[j], target);
    }
}

static float sc02_bank(unsigned mask, const uint16_t caps[4])
{
    unsigned sum = 0;
    for (unsigned b = 0; b < 4; ++b)
        if (mask & (1u << b))
            sum += caps[b];
    return (float)sum;
}
static float sc02_gain(unsigned code, int path)
{
    /* Capacitor weights on the voice, FRIC1 and FRIC2 inputs. */
    static const uint16_t caps[3][4] = {
        {220, 430, 870, 1800}, {270, 512, 1068, 2160}, {270, 530, 1082, 2160}};
    static const float total[3] = {3320, 4010, 4042};
    return sc02_bank(code, caps[path]) / total[path];
}

static int sc02_controls(sc02_voice *v, float art_step, float amp_step)
{
    if (v->elapsed < v->duration)
        ++v->elapsed;
    unsigned t = 16 * v->elapsed;
    int pw0 = t >= v->voice_phase * v->duration;
    int pw1 = t >= v->noise_phase * v->duration;
    unsigned permit = (v->flags >> 2) & 1;
    if (pw1) {
        v->pw3 = !(v->flags & 2); /* CTRL is low while Stimmverk sings. */
        if ((v->pw2 || permit) && (!v->field[SC02_FA].value || (pw0 && v->amp_count < 2)))
            v->early = (v->flags >> 3) & 1;
    }
    v->pw2 = (uint8_t)permit;
    v->art_clock += art_step;
    int art_tick = v->art_clock >= 1;
    if (art_tick) {
        v->art_clock -= 1;
        sc02_step(&v->field[SC02_Q]);
        if (permit || v->ru_tract ||
            (!(v->command.code & 32) && !v->field[SC02_VA].value && !v->field[SC02_FA].value)) {
            sc02_step(&v->field[SC02_F1]);
            sc02_step(&v->field[SC02_F2]);
            sc02_step(&v->field[SC02_F34]);
        }
    }
    v->amp_clock += amp_step;
    if (v->amp_clock >= 1) {
        v->amp_clock -= 1;
        if (pw0)
            sc02_step(&v->field[SC02_VA]);
        if (pw1)
            sc02_step(&v->field[SC02_FA]);
    }
    /* U68 advances every 128 XCK. The down-count stops when bits 3:1 clear. */
    v->counter_clock += SC02_XCK / (128.f * FS);
    if (v->counter_clock >= 1) {
        v->counter_clock -= 1;
        int opening = !v->pw3 && (v->field[SC02_VA].value || v->field[SC02_FA].value);
        if (opening && v->amp_count < 15)
            ++v->amp_count;
        if (!opening && v->amp_count >= 2)
            --v->amp_count;
    }
    return art_tick;
}

/* The four CD4006 shift-register sections concatenate as D1:D3:D2:D4.
 * The feedback taps and divide-by-15 forcing pulse come from sheet 6. */
static inline float sc02_noise(sc02_noise_source *v, float clock_step)
{
    v->clock += clock_step;
    while (v->clock >= 1) {
        v->clock -= 1;
        v->force_count = v->force_count == 15 ? 1 : v->force_count + 1;
        uint32_t r = v->bits;
        unsigned feedback = (r >> 17) ^ (r >> 9) ^ (r >> 4) ^ (r >> 3) ^ (v->force_count < 4);
        v->bits = ((r << 1) | (feedback & 1)) & 0x3ffff;
    }
    return (v->bits & (1u << 13)) ? -1.f : 1.f;
}

static const struct { float k, fixed; } sc02_tuning[4] = {
    {.0032919483f, 1.5534412f}, {.02837f, 1.75f}, {.03795f, 4.07f}, {.0495f, 8.35f}
};

static inline float sc02_centre(unsigned formant, float code)
{
    return (SC02_FILTER_HZ / 3.141592654f) *
           asinf(.5f * sqrtf(sc02_tuning[formant].k * (sc02_tuning[formant].fixed + code)));
}
/* Inverse of the native capacitor-grid frequency law at a reader's locus. */
static uint8_t sc02_formant_code(unsigned formant, float hz)
{
    float s = 2 * sinf(hz * (3.141592654f / SC02_FILTER_HZ));
    return (uint8_t)lroundf(fmaxf(0, fminf(15, s*s/sc02_tuning[formant].k - sc02_tuning[formant].fixed)));
}
static inline float sc02_f4_bank(unsigned code)
{
    static const uint16_t caps[4] = {200, 400, 820, 1620};
    return sc02_bank(code, caps) / 200.f;
}

static void sc02_formants(const sc02_voice *v, const float offset[3], float hz[5], float bw[5])
{
    float f1 = fminf(15, fmaxf(0, v->field[SC02_F1].value + offset[0]));
    float f2 = fminf(15, fmaxf(0, v->field[SC02_F2].value + offset[1]));
    float f34 = fminf(15, fmaxf(0, v->field[SC02_F34].value + offset[2]));
    unsigned lo = (unsigned)f34, hi = lo < 15 ? lo + 1 : lo;
    float f4 = sc02_f4_bank(lo) + (f34 - lo) * (sc02_f4_bank(hi) - sc02_f4_bank(lo));
    hz[0] = sc02_centre(0, f1);
    hz[1] = sc02_centre(1, f2);
    hz[2] = sc02_centre(2, f34);
    hz[3] = sc02_centre(3, f4);
    hz[4] = .24f * SC02_FILTER_HZ;
    bw[0] = .0027834166f * SC02_FILTER_HZ;
    bw[1] = .0040f * SC02_FILTER_HZ * (1 + .5f * v->field[SC02_Q].value);
    bw[2] = .0060f * SC02_FILTER_HZ;
    bw[3] = .0076f * SC02_FILTER_HZ;
    bw[4] = .0600f * SC02_FILTER_HZ;
}

/* Smear moves vowels around a ring of SSI-263A targets on its own DAC grid. */
static void sc02_offsets(const sc02_voice *v, int phone, float smear, float delta[3])
{
    static const uint8_t ring[] = {SC02_AH, SC02_E, SC02_A, SC02_AE, SC02_O, SC02_U};
    static const int field[] = {SC02_F1, SC02_F2, SC02_F34};
    const uint8_t *row=sc02_rom[v->command.code];
    if (ph_vowel(phone) && smear != .5f) {
        int base = 0, best = 10000;
        for (int i = 0; i < 6; ++i) {
            int distance = 0;
            for (int j = 0; j < 3; ++j) {
                int target = v->ru_tract ? v->field[field[j]].target : row[field[j]] >> 4;
                int d = target - (sc02_rom[ring[i]][field[j]] >> 4);
                distance += d * d;
            }
            if (distance < best) {
                base = i;
                best = distance;
            }
        }
        float p = base + (smear - .5f) * 6 + 6;
        int index = (int)p;
        for (int j = 0; j < 3; ++j) {
            float a = sc02_rom[ring[index % 6]][field[j]] >> 4,
                  b = sc02_rom[ring[(index + 1) % 6]][field[j]] >> 4;
            delta[j] = a + (p - index) * (b - a) - (sc02_rom[ring[base]][field[j]] >> 4);
        }
    }
    if (!v->ru_tract && (phone == PH_NY || (phone >= PH_RU_B && phone <= PH_RU_X && phone != PH_RU_R))) {
        for (int j = 1; j < 3; ++j)
            delta[j] += .25f * ((sc02_rom[SC02_Y][field[j]] >> 4) - (row[field[j]] >> 4));
    }
}

static sc02_pole sc02_section(float hz, float bw)
{
    hz = fmaxf(50, hz);
    float g = tanf((3.141592654f / FS) * hz);
    float a = 1 / (1 + g * (g + fmaxf(25, bw) / hz));
    return (sc02_pole){a, g * a, g * g * a};
}

static inline sc02_pole sc02_cached_pole(sc02_pole_cache *cache,float hz,float width)
{
    if(cache->hz!=hz || cache->width!=width) {
        cache->hz=hz;
        cache->width=width;
        cache->pole=sc02_section(hz,width);
    }
    return cache->pole;
}
static inline float sc02_lowpass(sc02_history *h, sc02_pole p, float in)
{
    float d = in - h->i2, band = p.a1 * h->i1 + p.a2 * d, low = h->i2 + p.a2 * h->i1 + p.a3 * d;
    h->i1 = 2 * band - h->i1;
    h->i2 = 2 * low - h->i2;
    return low;
}
static unsigned sc02_filter_codes(const sc02_voice *v)
{
    return v->field[SC02_F1].value | (v->field[SC02_F2].value << 4) | (v->field[SC02_Q].value << 8) |
           (v->field[SC02_F34].value << 12);
}
static void sc02_sections(sc02_voice *v, const float offset[3], const float scale[5], float spread,
                          sc02_pole poles[5])
{
    float hz[5], bw[5];
    sc02_formants(v, offset, hz, bw);
    /* Track and Shift move the tract together. Limit that transposition
     * as a unit so multiple high-Q sections cannot pile up at Nyquist. */
    float highest = 0;
    for (int i = 0; i < 5; ++i)
        highest = fmaxf(highest, hz[i] * scale[i]);
    float transpose = highest > .43f * FS ? (.43f * FS) / highest : 1;
    for (int i = 0; i < 5; ++i) {
        float ratio = scale[i] * transpose;
        poles[i] = sc02_cached_pole(&v->pole_cache[i],hz[i] * ratio, bw[i] * ratio * spread);
    }
}

/* U60 counts 11..14. Each pitch interval keeps the same four-clock
 * pulse width in seconds, including the octaves and fifth from Divide. */
static int32_t sc02_pulse(uint32_t phase, uint32_t increment, const void *shape)
{
    uint32_t width = (uint32_t)fmin(2147483648., increment * (4.0 * FS / SC02_FILTER_HZ));
    int32_t native = -osc_pulse(phase, increment, width);
    if (!shape) return native;
    /* At low pitches the fundamental of the four-clock pulse scales with
     * its duty cycle. Match that level separately for each Divide interval. */
    float level = fminf(1, width * (4.f / 4294967296.f));
    return (int32_t)(32768 * chip_edge_pulse(shape, native / 32768.f, level, phase, increment));
}

static int sc02_stop_release(unsigned phone, unsigned stage)
{
    /* KV is already open. Only release commands with the closure bit active. */
    const ssi_row *rows = jv_ssi_rows();
    return rows && jv_chip_stop_release(phone,stage) && !(rows[sc02_map[phone]][2] & 2);
}

static void sc02_render(sc02_voice *v, const sc02_command *command, const voice_slot *track, voice_t *voice,
                        const sing_t *s, const vmod_t *m, const float *carrier, float *out, int frames)
{
    /* Phasor RATE 8, DR 0, ART 7. A short reader event keeps the PW
     * delays at the same fractions of its own duration. */
    /* Gate edges and D release pulses are synchronous across a unison stack. */
    const float transient_gain = m->unison_layers > 1 ? 1.f / sqrtf((float)m->unison_layers) : 1.f;
    float rate = (float)jv_control_values[JV_CTRL_SPEECH_RATE] * 127;
    static const lex_syllable ordinary = {0};
    const lex_syllable *syllable = command && command->native ? &ordinary : sy_model_syllable(s,JV_VTRX_SV02);
    float duration_scale = rate < 32 ? .1f + .9f * rate / 32 : 1 + (rate - 32) * 5 / 95;
    unsigned nominal =
        (unsigned)lroundf(FS * (4.f * 4096 * (16 - SC02_RATE) / SC02_XCK) * duration_scale);
    unsigned phone = sing_phon(s);
    const phon_t *rhotic = jv_chip_rhotic(s,phone);
    if (!v->initialized ||
        (command && (command->id != v->command.id || command->code != v->command.code || command->native != v->command.native))) {
        sc02_command next = command ? *command : (sc02_command){0, 0, SC02_PA};
        const uint8_t *row = sc02_rom[next.code];
        uint8_t tract_row[8];
        const lex_sound_rule *rule = !next.native ?
            sy_sound_rule(s,s->jv_word_lang,JV_VTRX_SV02) : NULL;
        const phon_t *ru = next.native || next.code==SC02_PA ? NULL : jv_ru_chip_profile(s,phone);
        const phon_t *locus = ru;
        if (!locus && !next.native) locus = phone == PH_AX ? &PHON[PH_AX] : rhotic;
        if (rule && rule->vowel_profile && s->i==s->nu)
            locus = &PHON[rule->vowel_profile]; /* front the vowel while retaining E2's drive */
        if (next.code != SC02_PA && locus) {
            memcpy(tract_row,row,sizeof tract_row);
            tract_row[0] = (row[0] & 15) | (sc02_formant_code(0,locus->f1) << 4);
            tract_row[1] = (row[1] & 15) | (sc02_formant_code(1,locus->f2) << 4);
            tract_row[3] = (row[3] & 15) | (sc02_formant_code(2,locus->f3) << 4);
            if (ru && (phone==PH_L || phone==PH_RU_L))
                tract_row[5] = (row[5] & 15) | (ru->av & 0xf0);
            row = tract_row;
        }
        /* While a phonated tract opens into the next vowel, move its drive
         * with its formants. Holding M's high VA until the vowel's PW0
         * created an accent before the amplitude DAC could catch up. */
        int voiced_join = next.code != SC02_PA && ph_vowel(phone) && v->initialized &&
                          !v->pw3 && v->field[SC02_VA].value;
        int releasing_stop = next.code == SC02_PA && sc02_stop_release(phone,s->st) &&
                             v->initialized && v->command.code == sc02_map[phone];
        unsigned preceding_vowel = SC02_PA;
        if (s->i + 1u == s->nu) {
            if (next.code == syllable->onset_code) preceding_vowel = syllable->preceding_code;
        }
        int start_voiced = preceding_vowel != SC02_PA && !v->initialized;
        unsigned previous_code = v->initialized ? v->command.code : SC02_PA;
        sc02_strobe(v, next, row, nominal, voice->age ^ voice->history.phase ^ 0x35629bdu);
        v->ru_tract = ru!=NULL;
        if (!next.native && s->i < s->np) {
            unsigned prev = s->i && !s->native[s->i - 1u].entry ? s->ph[s->i - 1u] : PH_SIL;
            /* Charge the voiced closure before its short release. */
            if (phone == PH_D && next.code == SC02_D)
                v->voice_phase = 0;
            v->d_release = phone == PH_D && releasing_stop;
            /* TS goes straight from the closed T row to S. PW1 opens the
             * gate and PW0 switches frication to the S cavity on that edge. */
            if (phone == PH_TS && next.code == SC02_S && previous_code == SC02_T)
                v->noise_phase = v->voice_phase = 0;
            if ((prev == PH_T || prev == PH_TS) && sc02_t_follower(phone)) {
                v->voice_phase = 0;
                if (phone == PH_S) {
                    v->noise_phase = 0;
                    if (previous_code == SC02_T && sc02_en_final_ts(s, s->i - 1u))
                        v->coda_s_burst = 3.f;
                }
                /* In both high-formant takes of zwei, the 3.6-6.8 kHz
                 * hiss drops by 22-26 dB on W. One FA step gives -23.5 dB
                 * relative to S at full drive. Keep the voice DAC independent. */
                if (prev == PH_TS && previous_code == SC02_S && phone == PH_V) {
                    v->coloured_noise_code = SC02_S;
                    v->noise_phase = 0;
                    sc02_set_dac(&v->field[SC02_FA], 1);
                }
            }
        }
        /* A new MIDI note gets a fresh chip. Start medial M/R with the
         * preceding vowel's voice level while the note envelope still attacks. */
        if (start_voiced) {
            v->field[SC02_VA].value = sc02_rom[preceding_vowel][5] >> 4;
            sc02_set_dac(&v->field[SC02_VA], row[5] >> 4);
        }
        if (syllable->onset_phase && next.code == syllable->nucleus_code)
            v->voice_phase = syllable->onset_phase;
        if (rule && rule->muted_coda && next.code == rule->muted_coda && s->i > s->nu)
            sc02_set_dac(&v->field[SC02_FA], 0); /* unreleased final /p/ */
        if (!next.native && next.code == SC02_THV) {
            v->coloured_noise_code = SC02_THV;
            if (rule && rule->frication && s->i+1u==s->nu) {
                /* Sung "the" falls between THV (FA=4) and Z (FA=15).
                 * Use the short PW delay so the voice and hiss start together. */
                sc02_set_dac(&v->field[SC02_FA],rule->frication);
                v->article_frication = 1;
                v->voice_phase = v->noise_phase = rule->pulse_delay;
            }
        }
        /* The manual reader supplies the tap/trill's tongue contacts.
         * Start charging VA at onset so PW0 cannot swallow the first contact. */
        if (next.quick_attack || voiced_join || rhotic || preceding_vowel != SC02_PA)
            v->voice_phase = 0;
        if (releasing_stop) v->noise_phase = 0;
    }
    float tongue = v->tongue_gain;
    v->tongue_gain = rhotic ? s->gv / 32768.f : 1;
    float tongue_step = (v->tongue_gain - tongue) / frames;
    unsigned art = syllable->tract_art_divisor && v->command.code == syllable->nucleus_code
                 ? 8 - syllable->tract_art_divisor : SC02_ART;
    float art_step =
        fminf(1, jv_chip_slew_rate() *
                     (SC02_XCK / (256.f * (16 - SC02_RATE) * (8 - art) * FS)) / duration_scale);
    /* In a short scheduled consonant the amplitude DAC only has the
     * interval after PW1 to establish its noise. A raw held code keeps the
     * native clock. */
    float amp_ticks = 16;
    if (v->command.samples && v->command.samples < nominal && v->field[SC02_FA].target)
        amp_ticks *= 16.f / (16 - v->noise_phase);
    float amp_step = fminf(1, fmaxf(SC02_XCK / (256.f * (16 - SC02_RATE) * FS * duration_scale),
                                    amp_ticks / v->duration));
    float offset[3] = {0}, scale[5];
    sc02_offsets(v, phone, (float)jv_control_values[JV_CTRL_SMEAR], offset);
    float shift = jv_fmt_adjust(fmt_ratio(track->settings.shift * 16 + jv_formant_offset16 +
                                          jv_formant_follow_offset(m->pitch16 - 60 * 16))) /
                  65536.f;
    for (int j = 0; j < 5; ++j) {
        scale[j] = shift * (jv_zerfall_scale(65536, j) / 65536.f);
        if (j < 3)
            scale[j] *= jv_choir_formant_scale(65536, j) / 65536.f;
    }
    float spread = fmt_ratio((64 - track->settings.resonance) * 4) / 65536.f;
    float clarity = (float)jv_control_values[JV_CTRL_ARTIC];
    /* Trim both noise inputs, including their decay into the vowel. */
    if (v->article_frication) clarity *= .70794578f; /* -3 dB */
    int breath = track->settings.breath;
    float tonal = jv_breath_voicing(breath) / 32767.f, air = .12f * breath / 127.f;
    float noise_step = (SC02_XCK / (64.f * FS)) * (jv_hiss_ratio_q16 / 65536.f);
    /* One filter-clock time constant approximates the capacitive coupling
     * of the late frication input (U152/U154). The early branch bypasses it. */
    const float late_step = 1 - expf(-SC02_FILTER_HZ / FS);
    /* The measured S peaks near 5 kHz and rolls off steeply above it.
     * A resonant low-pass approximates that response. Lisp scales the centre
     * and bandwidth together. The voiced tract and FRIC1 bypass it. */
    if (!v->field[SC02_FA].target && !v->field[SC02_FA].value && v->noise_level < .00001f)
        v->coloured_noise_code = 0;
    int shape_sibilant = v->coloured_noise_code || v->sibilant_mix > .00001f;
    sc02_pole front = {0};
    /* The measured TH has both a narrow 4.9 kHz peak and more low-band
     * energy than the differentiated late drive. Feed its resonator from
     * the noise DAC and keep the colour until frication has discharged. */
    unsigned colour = v->coloured_noise_code;
    int dental = colour == SC02_TH || colour == SC02_THV;
    float front_gain = .425f, tract_feed = 0;
    if (shape_sibilant) {
        float ratio = jv_hiss_ratio_q16 / 65536.f;
        float clock = SC02_FILTER_HZ * ratio;
        float centre = .24f, width = .032f;
        if (dental) {
            /* THV has 2.9 and 3.7 kHz shoulders below the 5 kHz peak.
             * A parallel input to the existing tract reproduces them. */
            centre = .233f;
            int voiced = colour == SC02_THV;
            width = voiced ? .027f : .021f;
            front_gain = voiced ? .24f : .22f;
            tract_feed = voiced ? .44f : 0;
        } else if (colour == SC02_Z && !v->command.native) {
            centre = .236f;
            width = .012f;
            front_gain = .21f;
            tract_feed = .16f;
        } else if (v->t_noise) {
            width = .021f;
            front_gain = .345f;
        }
        front = sc02_cached_pole(&v->pole_cache[5],centre * clock, width * clock);
    } else {
        v->sibilant_cavity = (sc02_history){0};
        v->sibilant_mix = 0;
    }
    if (carrier || fabsf(v->gate_edge) + fabsf(v->gate_mean) + fabsf(v->gate_smooth) < 1e-10f)
        v->gate_edge = v->gate_mean = v->gate_smooth = 0;
    int gate_active = v->gate_smooth || v->gate_edge || v->gate_mean;
    float amount[2], step[2];
    int colour_active = vtrx_bleed_ramp(v->colour_amount, amount, step, 2, frames);
    /* U68 runs at XCK/128. Keep the pickup within the host bandwidth. */
    const float tick_hz = SC02_XCK / 128.f;
    const float tick_gain = tick_hz < m->output_nyquist
        ? fminf(1.f, 20.f * (1.f - tick_hz / m->output_nyquist)) : 0.f;
    uint32_t phase = voice->history.phase;
    int buzz = fmt_buzz(track->settings.buzz, voice, m);
    const int grain_active = jv_grain_active();
    const int dry_carrier = jv_carrier_dry(m->divide);
    jv_divide_state *divide_phase = jv_control_values ? jv_divide : NULL;
    chip_edge_block edge = chip_edge_prepare(&v->edge, track, voice, m, s, buzz, frames);
    uint32_t stable_width = (uint32_t)fmin(2147483648., m->inc * (4.0 * FS / SC02_FILTER_HZ));
    const chip_edge_block *pulse_shape = edge.active ? &edge : NULL;
    sc02_pole poles[5];
    unsigned codes = sc02_filter_codes(v);
    sc02_sections(v, offset, scale, spread, poles);
    unsigned last_va = 16, last_fa = 16, last_route = 2;
    float va = 0, fa = 0;
    /* The isolated THV and Z need one more voice DAC step on FRIC2.
     * The measured V -> Z retains FRIC1 and its native voice level. */
    int trim_late_voice = !v->command.native && v->field[SC02_VA].target == 2 &&
                          (v->command.code == SC02_Z || v->command.code == SC02_THV);
    for (int i = 0; i < frames; ++i) {
        uint32_t increment = chip_edge_increment(&v->edge, &edge, phase, m->inc, carrier != NULL);
        phase += increment;
        int art_tick = sc02_controls(v, art_step, amp_step);
        if (trim_late_voice && !v->early) {
            sc02_set_dac(&v->field[SC02_VA], 3);
            trim_late_voice = 0;
        }
        if (art_tick) {
            unsigned now = sc02_filter_codes(v);
            if (now != codes) {
                sc02_sections(v, offset, scale, spread, poles);
                codes = now;
            }
        }
        if (last_va != v->field[SC02_VA].value) {
            last_va = v->field[SC02_VA].value;
            va = sc02_gain(last_va, 0);
        }
        if (last_fa != v->field[SC02_FA].value || last_route != v->early) {
            last_fa = v->field[SC02_FA].value;
            last_route = v->early;
            fa = sc02_gain(last_fa, v->early ? 1 : 2);
        }
        /* Interpolate edges over roughly one filter cycle. Downstream
         * sections retain their charge when either noise switch moves. */
        v->voice_level += .36f * (va - v->voice_level);
        v->noise_level += .36f * (fa - v->noise_level);
        v->early_mix += .36f * (v->early - v->early_mix);
        float bit = (last_fa && !v->pw3) || breath ? sc02_noise(&v->frication, noise_step)
                                                   : (v->frication.bits & (1u << 13) ? -1.f : 1.f);
        float grain = (grain_active ? jv_grain_noise(32767) : 32767) / 32768.f;
        float white = bit * grain;
        float noise = white;
        if (v->pw3)
            noise = -grain;
        else if (last_va && phase >= 0x80000000u)
            noise += tonal * (-grain - white);
        /* C150 couples changes of the frication drive into F5 even while
         * FRIC2 is open. Take the edge before the amplitude DAC so a gain
         * change alone cannot excite the capacitor. */
        float noise_gain = v->noise_level * clarity;
        /* Approximate the observed decay of T frication. Carry the envelope
         * across a PA strobe until a new fricative takes over. */
        if (v->t_noise) {
            if (!v->pw3 && v->command.code != SC02_T)
                v->burst_level *= .99874f; /* 18 ms at 44.1 kHz */
            noise_gain *= v->burst_level;
            if (!last_fa && !v->field[SC02_FA].target && v->noise_level < .00001f)
                v->t_noise = 0;
        }
        /* The release peak in "robots" sits about 11 dB above the sustained
         * hiss. Let the extra frication decay into the normal S drive. */
        if (v->coda_s_burst > .0001f) {
            noise_gain *= 1 + v->coda_s_burst;
            v->coda_s_burst *= .9968f; /* 7 ms at the fixed 44.1 kHz engine rate */
        }
        float noise_edge = (noise - v->previous_noise) * noise_gain;
        v->previous_noise = noise;
        v->noise_dc += .012f * (noise - v->noise_dc);
        noise = (noise - v->noise_dc) * noise_gain;
        float source;
        if (carrier)
            source = jv_excitation(carrier[i], 32767, jv_external_scale) / 32768.f;
        else {
            int32_t wave = edge.active ? sc02_pulse(phase, increment, pulse_shape)
                                       : -osc_pulse(phase, increment, stable_width);
            if (dry_carrier) {
                if (divide_phase) jv_track_divide_phase(divide_phase, phase);
            } else {
                wave = jv_carrier_wave(wave, phase, increment);
                wave = jv_mix_divide(wave, phase, increment, m->divide, sc02_pulse, pulse_shape);
            }
            source = wave * (1.f / 32768) * (jv_osc_gain_q15 * (1.f / 32768));
            source = chip_edge_source(&v->edge, &edge, source);
        }
        tongue += tongue_step;
        float breath_noise = air * white;
        if (edge.active && phase >= edge.glottis.closure) breath_noise *= 1 - .5f * edge.mix;
        float x = v->voice_level * (source * tonal + breath_noise) * tongue;
        float drive = m->release_drive ? m->release_drive[i] : 1;
        x *= drive;
        /* Approximate the D opening with a short pressure pulse while the
         * output gate rises. The oscillator keeps its phase at bass pitches
         * where no glottal pulse may fall inside the release. */
        float pressure = 0;
        if (v->d_release && !carrier) {
            float tick = v->elapsed * (SC02_XCK / (128.f * FS));
            float u = (tick - 7) * .25f;
            if (fabsf(u) < 1) {
                float shape = 1 - u*u;
                float pulse = -.55f * shape * shape;
                pressure = transient_gain * pulse * v->voice_level * tonal * drive *
                           (jv_osc_gain_q15 * (1.f / 32768));
            }
        }
        noise *= drive;
        noise_edge *= drive;
        x = sc02_lowpass(&v->tract[0], poles[0], x + pressure);
        x = sc02_lowpass(&v->tract[1], poles[1], x);
        float late_mix = 1 - v->early_mix;
        float tract_mix = v->early_mix + tract_feed * late_mix;
        x += .00368f * noise * tract_mix;
        x = sc02_lowpass(&v->tract[2], poles[2], x);
        x = sc02_lowpass(&v->tract[3], poles[3], x);
        /* The late-path calibration below already includes C150 when FRIC2
         * is closed. For FRIC1 approximate its ungated contribution from
         * C150/C151 (1150/3700 pF), active on one of the two clock phases. */
        const float edge_gain = .0700f * .5f * 1150.f / (1150.f + 3700.f);
        x += edge_gain * noise_edge * tract_mix;
        x = sc02_lowpass(&v->tract[4], poles[4], x);
        v->late_low += late_step * (noise - v->late_low);
        float late = noise - v->late_low;
        if (shape_sibilant) {
            float filtered = sc02_lowpass(&v->sibilant_cavity, front, dental ? noise : late);
            v->sibilant_mix += .035f * ((v->coloured_noise_code != 0) - v->sibilant_mix);
            /* Calibrated to the AH -> S level in the direct Phasor probe. */
            late += v->sibilant_mix * (front_gain * filtered - late);
        }
        x += .0700f * late * late_mix;
        /* R3 holds AMP=12. Only the 300 and 600 pF plates can connect
         * at this setting (full output bank 76+150+300+600 pF). */
        unsigned mask = SC02_AMP & v->amp_count;
        float output_gain = ((mask & 4 ? 300.f : 0.f) + (mask & 8 ? 600.f : 0.f)) / 1126.f;
        if (colour_active) {
            amount[0] += step[0];
            amount[1] += step[1];
            float activity = fmaxf(v->voice_level, v->noise_level);
            // Parallel taps before the output gate. The tonal tap uses only the voiced source.
            v->wire_low += .19f * (source-v->wire_low);
            v->wire_band += .66f * (source-v->wire_low-v->wire_band);
            float tap = .72f * amount[0] * v->wire_band * v->voice_level * tonal * tongue;
            if (amount[1] > 0 && tick_gain > 0)
                tap += .030f * amount[1] * activity * tick_gain * sinf(6.283185307f * v->counter_clock);
            x += tap*drive;
        }
        x *= output_gain;
        /* The signed transient in Phasor B/D/K/P/T follows the gain edges. The
         * step response crosses zero after about 25 ms and returns to rest.
         * Model the changing output gain, including the following mute. */
        float gate_step = carrier ? 0 : v->last_output_gain - output_gain;
        v->last_output_gain = output_gain;
        if (gate_step) gate_active = 1;
        if (gate_active) {
            v->gate_edge += transient_gain * gate_step * drive - .00103f * v->gate_edge;
            v->gate_mean += .00103f * (v->gate_edge - v->gate_mean);
            v->gate_smooth += .014f * (v->gate_edge - v->gate_mean - v->gate_smooth);
        }
        v->out_dc += .0043f * (x - v->out_dc);
        /* One fixed calibration to the plugin voice bus for all phones. */
        float output = chip_edge_output(&v->edge, &edge, x - v->out_dc + .49f * v->gate_smooth);
        out[i] = output * amp_at(m, i) * 2048.f;
    }
    voice->history.phase = phase;
}

static uint8_t sc02_phone_for(const sing_t *s, unsigned phone)
{
    if (s->i<s->np && s->ph[s->i]==phone) {
        native_span span=s->native[s->i];
        if (span.entry==REPEAT_SSI) return span.first;
        if (!span.entry && span.count==JV_VTRX_SV02)
            return sc02_stop_release(phone,s->st) ? SC02_PA : span.first;
    }
    const lex_syllable *syllable = sy_model_syllable(s,JV_VTRX_SV02);
    if (syllable->nucleus_code && s->i == s->nu && ph_vowel(phone))
        return syllable->nucleus_code;
    if (sc02_stop_release(phone,s->st)) return SC02_PA;
    switch (phone) {
    case PH_CH:
        return s->st ? SC02_SCH : SC02_T;
    case PH_TS:
        return s->st ? SC02_S : SC02_T;
    case PH_J:
        return s->st ? SC02_J : SC02_D;
    case PH_RT:
        return s->jv_word_lang == LG_FR ? SC02_R2 : s->jv_word_lang == LG_DE ? SC02_R1 : SC02_R;
    case PH_RR:
    case PH_RU_R:
        /* The ROM has three rhotics and no trill. A short coronal closure
         * interrupts the rhotic in languages whose reader requests one. */
        if (!jv_chip_rhotic(s,phone) && s->jv_trill_tick &&
            (s->jv_trill_tick - 1) % sy_ms(32) >= sy_ms(32) - sy_ms(9))
            return SC02_D;
        return sc02_map[phone];
    case PH_X:
        return (s->ich_mask & (1u<<s->i)) ? SC02_SCH : SC02_HF;
    default:
        return sc02_map[phone];
    }
}

/* Repeated writes to the same ROM row still strobe the chip. Give every
 * write at least one control block, and divide the rest by its DR weight. */
static sc02_command sc02_repeat_command(native_span span, uint32_t id, unsigned blocks, unsigned age)
{
    native_interval run=native_interval_at(span,blocks,age);
    return (sc02_command){(id<<6)+run.index,run.blocks*CTL,(uint8_t)(native_byte(span,run.index)&63),1};
}

static sc02_command sc02_phone_command(const sing_t *s, unsigned phone, uint32_t id, uint32_t samples)
{
    uint8_t code = sc02_phone_for(s, phone);
    if ((phone == PH_RR || phone == PH_RU_R) && !jv_chip_rhotic(s,phone)) {
        /* Each interruption is a new ROM strobe. Its PW delays must fit
         * the interruption itself, including when the reader holds the R. */
        unsigned blocks = code == SC02_D ? sy_ms(9) : sy_ms(32) - sy_ms(9);
        if (!samples || samples > blocks * CTL)
            samples = blocks * CTL;
    }
    return (sc02_command){id, samples, code};
}
