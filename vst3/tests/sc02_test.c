/* SPDX-License-Identifier: GPL-3.0-only
 * Direct SSI-263A register probes, at the nominal Phasor settings.
 * An optional output file receives successive 400 ms mono float32 holds. */
#include "../src/VoiceEngine.c"
#include <assert.h>
#include <stdio.h>

enum { HOLD = FS * 400 / 1000, START = FS * 200 / 1000, END = FS * 350 / 1000 };
typedef struct {
    sc02_voice chip;
    voice_t oscillator;
    sing_t singer;
    vmod_t mod;
    uint32_t id;
    int reader;
    float buffer[HOLD];
    FILE *capture;
} probe;

static jv_engine *prepare(probe *p)
{
    jv_engine *e = jv_create();
    assert(e);
    jv_control(e, JV_CTRL_SHIFT, .5);
    jv_control(e, JV_CTRL_FORMANT_TRACK, 0);
    jv_control(e, JV_CTRL_RESONANCE, 64. / 127);
    jv_control(e, JV_CTRL_SPEECH_RATE, 32. / 127);
    jv_control(e, JV_CTRL_ARTIC, 1);
    jv_control(e, JV_CTRL_BREATH, 0);
    jv_hiss_ratio_q16 = 65536;
    jv_zerfall_amount = .5f;
    jv_formant_adjust_q16 = jv_formant_offset16 = 0;
    jv_grain = &e->grain[1];
    jv_divide = &e->divide[1];
    jv_carrier_shape = &e->carrier_shape[1];
    jv_pwm_smooth = &e->pwm_smooth[1];
    jv_osc_gain_q15 = jv_external_scale = 32768;
    /* R1=6F R2=8E. MIDI sets the oscillator to the corresponding inflection. */
    unsigned inflection = ((0x8e & 8) << 8) | (0x6f << 3) | (0x8e & 7);
    double pitch = SC02_XCK / (8. * (4096 - inflection));
    p->mod.inc = (uint32_t)llround(4294967296. * pitch / FS);
    p->mod.pitch16 = 45 * 16;
    p->mod.shape = 64 << 8;
    p->mod.amp0 = p->mod.amp1 = 32767;
    p->oscillator.age = 73;
    p->singer.np = 1;
    p->singer.ph[0] = PH_A;
    p->singer.jv_word_lang = LG_EN;
    return e;
}

static double hold(probe *p, int code, int impulse, int slot, unsigned replacement)
{
    sc02_command command = {++p->id, 0, (uint8_t)code, !p->reader};
    uint8_t row[8];
    memcpy(row, sc02_rom[code], sizeof row);
    if (slot >= 0)
        row[slot] = (uint8_t)((row[slot] & 15) | (replacement << 4));
    unsigned nominal = (unsigned)lround(FS * 131072. / SC02_XCK);
    sc02_strobe(&p->chip, command, row, nominal, 0x73a16u);
    for (int i = 0; i < HOLD; i += CTL) {
        int n = HOLD - i < CTL ? HOLD - i : CTL;
        float input[CTL] = {0};
        if (impulse && START >= i && START < i + n)
            input[START - i] = .125f;
        sc02_render(&p->chip, &command, &trk[1], &p->oscillator, &p->singer, &p->mod,
                    impulse ? input : NULL, p->buffer + i, n);
    }
    double square = 0;
    for (int i = 0; i < HOLD; ++i) {
        p->buffer[i] /= 8192.f * 32767;
        assert(isfinite(p->buffer[i]));
        if (i >= START && i < END)
            square += (double)p->buffer[i] * p->buffer[i];
    }
    if (p->capture)
        assert(fwrite(p->buffer, sizeof(float), HOLD, p->capture) == HOLD);
    return square / (END - START);
}

/* Hann-windowed Goertzel bins on the actual 150 ms record. */
static double band_fraction(const float *samples, unsigned low_hz, unsigned high_hz)
{
    enum { N = END - START };
    double window[N], mean = 0, sum = 0, high = 0;
    for (int i = 0; i < N; ++i)
        mean += samples[i] / (double)N;
    for (int i = 0; i < N; ++i)
        window[i] = (samples[i] - mean) * (.5 - .5 * cos(6.283185307179586 * i / (N - 1)));
    for (int k = 1; k * FS <= 20000 * N; ++k) {
        if (k * FS < 20 * N)
            continue;
        double coefficient = 2 * cos(6.283185307179586 * k / N), a = 0, b = 0;
        for (int i = 0; i < N; ++i) {
            double next = window[i] + coefficient * a - b;
            b = a;
            a = next;
        }
        double energy = a * a + b * b - coefficient * a * b;
        sum += energy;
        if ((unsigned)(k * FS) > low_hz*N && (unsigned)(k * FS) <= high_hz*N)
            high += energy;
    }
    assert(sum > 0);
    return high / sum;
}

/* At the upper Track limit every section should retain its interval to F5.
 * Clamping each centre separately used to stack several resonances. */
static void high_track(sc02_voice *chip)
{
    const float offset[3] = {0}, scale[5] = {16, 16, 16, 16, 16};
    float hz[5], bw[5];
    sc02_pole pole[5];
    sc02_formants(chip, offset, hz, bw);
    sc02_sections(chip, offset, scale, .4f, pole);
    for (int i = 0; i < 5; ++i) {
        double centre = atan(pole[i].a2 / pole[i].a1) * FS / 3.141592653589793;
        assert(fabs(centre / (.43 * FS) - hz[i] / hz[4]) < 1e-5);
    }
}

/* Swap a sidechain during a held vowel. Opposite histories must mirror each
 * other even while the previously driven channel is still ringing. */
static void external_stereo(void)
{
    jv_engine *pair[] = {jv_create(), jv_create()};
    for (int k = 0; k < 2; ++k) {
        assert(pair[k]);
        jv_seed(pair[k], 123);
        jv_control(pair[k], JV_CTRL_VTRX, 1);
        jv_control(pair[k], JV_CTRL_EXT_INPUT, 1);
        jv_control(pair[k], JV_CTRL_BREATH, 0);
        jv_text(pair[k], "aa", LG_EN);
        jv_note_on(pair[k], 0, 48, 100, 0, 1);
    }
    float tone[CTL], zero[CTL] = {0}, al[CTL], ar[CTL], bl[CTL], br[CTL];
    double energy[2] = {0};
    for (int block = 0; block < 180; ++block) {
        for (int i = 0; i < CTL; ++i)
            tone[i] = (float)(.15 * sin(6.283185307179586 * 330 * (block * CTL + i) / FS));
        int swap = block >= 90;
        const float *left = swap ? zero : tone;
        const float *right = swap ? tone : zero;
        jv_render_input(pair[0], left, right, al, ar);
        jv_render_input(pair[1], right, left, bl, br);
        for (int i = 0; i < CTL; ++i) {
            assert(al[i] == br[i] && ar[i] == bl[i]);
            if (!swap)
                assert(ar[i] == 0);
            float active = swap ? ar[i] : al[i];
            energy[swap] += active * active;
        }
    }
    assert(energy[0] > .001 && energy[1] > .001);
    jv_destroy(pair[0]);
    jv_destroy(pair[1]);
}

/* The signed baseline and frication are independent features of a T release.
 * Use a five-ms mean for the former and first differences for the latter. */
static void release_window(const float *samples, unsigned ms, double *mean, double *noise)
{
    unsigned start = FS * ms / 1000, count = FS / 200;
    double sum = 0, square = 0;
    for (unsigned i = start; i < start + count; ++i) {
        double delta = samples[i] - samples[i - 1];
        sum += samples[i];
        square += delta * delta;
    }
    *mean = sum / count;
    *noise = sqrt(square / count);
}

static void t_release(void)
{
    static probe p;
    jv_engine *e = prepare(&p);
    double vowel = sqrt(hold(&p, SC02_AH, 0, -1, 0));
    double mean, burst, tail;
    hold(&p, SC02_T, 0, -1, 0);
    release_window(p.buffer, 51, &mean, &tail);
    assert(mean > .5 * vowel);
    hold(&p, SC02_PA, 0, -1, 0);
    release_window(p.buffer, 51, &mean, &burst);
    assert(mean < -.5 * vowel && burst > .015 * vowel);
    release_window(p.buffer, 75, &mean, &tail);
    assert(tail < .3 * burst);
    release_window(p.buffer, 390, &mean, &tail);
    assert(fabs(mean) < .00002 * vowel);
    jv_destroy(e);
}

static void nasal_to_vowel(void)
{
    jv_engine *e = jv_create();
    assert(e);
    jv_control(e,JV_CTRL_VTRX,jv_vtrx_normalized(JV_VTRX_SV02));
    jv_control(e,JV_CTRL_SPEECH_RATE,32./127);
    assert(jv_speak_start(e,"the man machine",LG_EN,NULL,NULL,1,0,50,105,1));
    int opened = 0;
    while (e->speak.count) {
        float audio[CTL];
        jv_render(e,audio);
        const sc02_voice *v = &e->sv02[1][0];
        if (v->command.code == SC02_THV) {
            assert(v->article_frication && v->coloured_noise_code == SC02_THV);
            assert(v->field[SC02_FA].target == 10);
        }
        if (v->command.code != sc02_map[PH_EN_AE_BACK] || v->field[SC02_F1].value != v->field[SC02_F1].target) continue;
        /* The open vowel of "man" must not be driven by the previous M's high VA. */
        assert(v->field[SC02_VA].value <= v->field[SC02_VA].target + 1);
        opened = 1;
    }
    assert(opened);
    jv_destroy(e);
}

static void german_stop_timing(void)
{
    const char *words[] = {"stop", "Stopp"};
    for (unsigned i = 0; i < NELEM(words); ++i) {
        jv_engine *e = jv_create();
        assert(e);
        jv_control(e, JV_CTRL_VTRX, jv_vtrx_normalized(JV_VTRX_SV02));
        jv_control(e, JV_CTRL_SPEECH_RATE, 32. / 127);
        jv_text(e, words[i], LG_DE);
        jv_note_on(e, 0, 31, 105, 0, 1);
        int muted = 0, release = -1, voiced = -1, endings = 0, previous = SC02_PA;
        for (int b = 0; b < 350; ++b) {
            float audio[CTL];
            if (b == 230) jv_note_off(e, 0, 31, 1);
            jv_render(e, audio);
            const sc02_voice *v = &e->sv02[1][0];
            int code = v->command.code;
            if (code == SC02_T && v->pw3) ++muted;
            if (code == SC02_PA && previous == SC02_T) release = b;
            if (code == SC02_O && v->field[SC02_VA].value && voiced < 0) voiced = b;
            if (code == SC02_P && previous != code) {
                assert(v->field[SC02_FA].target == 0);
                ++endings;
            }
            previous = code;
        }
        assert(muted * CTL > FS * 118 / 1000 && muted * CTL < FS * 140 / 1000);
        assert(release >= 0 && voiced > release && (voiced - release) * CTL < FS / 40);
        assert(endings == 1);
        jv_destroy(e);
    }
}

/* No dictionary override: the vowel must open under the T burst for both
 * German and English (which otherwise schedules a long aspiration). */
static void t_to_vowel(const char *word, int lang, double rate)
{
    jv_engine *e = jv_create();
    assert(e);
    jv_control(e, JV_CTRL_VTRX, jv_vtrx_normalized(JV_VTRX_SV02));
    jv_control(e, JV_CTRL_SPEECH_RATE, rate);
    jv_text(e, word, lang);
    jv_note_on(e, 0, 43, 105, 0, 1);
    int previous = SC02_PA, release = -1, voiced = -1;
    for (int block = 0; block < 400; ++block) {
        float audio[CTL];
        jv_render(e, audio);
        const sc02_voice *v = &e->sv02[1][0];
        if (previous == SC02_T && v->command.code == SC02_PA) release = block;
        if (release >= 0 && ph_vowel(sing_phon(&sing[1])) && v->field[SC02_VA].value) {
            voiced = block;
            break;
        }
        previous = v->command.code;
    }
    assert(release >= 0 && voiced > release && (voiced - release) * CTL < FS * 35 / 1000);
    jv_destroy(e);
}

/* A German TS must open directly into S. The following W keeps the
 * sibilant tail while its separate voice DAC charges. */
static void ts_to_labial(void)
{
    jv_engine *e = jv_create();
    assert(e);
    jv_control(e, JV_CTRL_VTRX, jv_vtrx_normalized(JV_VTRX_SV02));
    jv_control(e, JV_CTRL_SPEECH_RATE, 32. / 127);
    jv_text(e, "zwar", LG_DE);
    jv_note_on(e, 0, 39, 105, 0, 1);
    unsigned previous = SC02_PA;
    int opened = -1, voiced = -1, vowel = -1;
    for (int block = 0; block < 300 && vowel < 0; ++block) {
        float audio[CTL];
        jv_render(e, audio);
        const sc02_voice *v = &e->sv02[1][0];
        if (previous == SC02_T && v->command.code == SC02_S) {
            assert(!v->pw3 && v->field[SC02_FA].value);
            opened = block;
        }
        if (previous == SC02_S && v->command.code == SC02_V) {
            assert(v->coloured_noise_code == SC02_S && v->voice_phase == 0);
            assert(v->field[SC02_FA].target == 1 && v->field[SC02_VA].target == sc02_rom[SC02_V][5] >> 4);
            voiced = block;
        }
        if (previous == SC02_V && v->command.code == SC02_AH)
            vowel = block;
        previous = v->command.code;
    }
    assert(opened >= 0 && voiced > opened && vowel > voiced);
    assert((voiced - opened) * CTL > .070 * FS && (voiced - opened) * CTL < .095 * FS);
    assert((vowel - opened) * CTL > .095 * FS && (vowel - opened) * CTL < .120 * FS);
    jv_destroy(e);
}

/* At bass pitch the voiced release must survive even when the next
 * glottal period is longer than the release command. Measure the attack
 * relative to the same note's sustained vowel, after a first difference
 * to keep the gate's low-frequency step out of the measurement. */
static void voiced_d_attack(const char *word, int note, float max_edge_ratio)
{
    jv_engine *e = jv_create();
    assert(e);
    jv_control(e, JV_CTRL_VTRX, jv_vtrx_normalized(JV_VTRX_SV02));
    jv_control(e, JV_CTRL_SPEECH_RATE, 32. / 127);
    jv_text(e, word, LG_DE);
    jv_note_on(e, 0, note, 105, 0, 1);
    float last = 0, burst = 0, vowel = 0;
    int openings = 0, active = 0;
    for (int b = 0; b < 200; ++b) {
        float audio[CTL];
        jv_render(e, audio);
        const sc02_voice *v = &e->sv02[1][0];
        if (v->d_release && !active) ++openings;
        active = v->d_release;
        for (int i = 0; i < CTL; ++i) {
            float edge = fabsf(audio[i] - last);
            if (active) burst = fmaxf(burst, edge);
            if (b > 150 && ph_vowel(sing_phon(&sing[1]))) vowel = fmaxf(vowel, edge);
            last = audio[i];
        }
    }
    assert(openings == 1 && vowel > 0);
    assert(burst > .35f * vowel && burst < max_edge_ratio * vowel);
    jv_destroy(e);
}

static void german_vier(void)
{
    jv_engine *e = jv_create();
    assert(e);
    jv_control(e, JV_CTRL_VTRX, jv_vtrx_normalized(JV_VTRX_SV02));
    jv_control(e, JV_CTRL_SPEECH_RATE, 32. / 127);
    jv_text(e, "vier", LG_DE);
    jv_note_on(e, 0, 36, 105, 0, 1);
    unsigned expected[] = {SC02_F, SC02_E, SC02_UH}, next = 0, previous = SC02_PA;
    for (int b = 0; b < 350; ++b) {
        float audio[CTL];
        jv_render(e, audio);
        unsigned code = e->sv02[1][0].command.code;
        if (code != previous) {
            assert(next < NELEM(expected) && code == expected[next]);
            ++next;
            previous = code;
        }
    }
    assert(next == NELEM(expected));
    jv_destroy(e);
}

static void english_ts_coda(const char *word, unsigned syllables)
{
    jv_engine *e = jv_create();
    assert(e);
    jv_control(e, JV_CTRL_VTRX, jv_vtrx_normalized(JV_VTRX_SV02));
    jv_control(e, JV_CTRL_SPEECH_RATE, 32. / 127);
    jv_text(e, word, LG_EN);
    const sc02_voice *v = NULL;
    unsigned previous = SC02_PA, hiss_blocks = 0;
    for (unsigned n = 0; n < syllables; ++n) {
        jv_note_on(e, 0, 35, 105, 0, n + 1);
        for (int b = 0; b < 380; ++b) {
            float out[CTL];
            if (b == 166) jv_note_off(e, 0, 35, n + 1);
            jv_render(e, out);
            if (n + 1 != syllables) continue;
            if (!v) {
                for (int k = 1; k <= JV_MAX_VOICES; ++k)
                    if (e->ids[k] == (int)n + 1 && trk[k].voice.gate) v = &e->sv02[k][0];
                assert(v);
            }
            if (v->command.code == SC02_S) {
                if (!hiss_blocks) assert(previous == SC02_T && !v->pw3 && v->coda_s_burst > 1);
                ++hiss_blocks;
            }
            previous = v->command.code;
        }
    }
    assert(hiss_blocks * CTL > .15 * FS && hiss_blocks * CTL < .18 * FS);
    jv_destroy(e);
}

static void manual_the(void)
{
    jv_engine *e = jv_create();
    assert(e);
    jv_control(e, JV_CTRL_VTRX, jv_vtrx_normalized(JV_VTRX_SV02));
    jv_control(e, JV_CTRL_SPEECH_RATE, 32. / 127);
    jv_text(e, "the", LG_EN);
    jv_note_on(e, 0, 43, 105, 0, 1);
    unsigned blocks = 0;
    for (; blocks < 100; ++blocks) {
        float audio[CTL];
        jv_render(e, audio);
        const sc02_voice *v = &e->sv02[1][0];
        if (v->command.code == SC02_E2) {
            assert(v->field[SC02_F2].target == sc02_formant_code(1, PHON[PH_EH].f2));
            break;
        }
        assert(v->command.code == SC02_THV && v->coloured_noise_code == SC02_THV);
        assert(v->article_frication);
        assert(v->field[SC02_FA].target > 4 && v->field[SC02_FA].target < 15);
    }
    assert(blocks * CTL >= FS * 85 / 1000 && blocks * CTL <= FS * 115 / 1000);
    jv_destroy(e);
}

/* Automation saved by older hosts must leave SV02 on its ordinary reader. */
static void ordinary_dictionary(void)
{
    jv_engine *e=jv_create(); assert(e);
    jv_control(e,JV_CTRL_VTRX,1);
    uint8_t phones[SW_MAX];
    uint32_t ns;
    native_span spans[SW_MAX];
    for (unsigned old=0;old<=2;++old) {
        jv_control(e,JV_CTRL_RETIRED_DICTIONARY,old/2.);
        assert(!e->controls[JV_CTRL_RETIRED_DICTIONARY]);
        assert(sy_manual_word(LG_EN,"camera",6,phones,&ns,spans)==6 && ns==3 && !spans[0].entry);
        assert(jv_speak_start(e,"machine",LG_EN,NULL,NULL,1,0,50,105,1));
        for (unsigned i=0;i<e->speak.count;++i) assert(!e->speak.events[i].native.entry);
    }
    char long_line[LYR_LEN];
    for (unsigned i=0;i<sizeof long_line-1;++i) long_line[i]=i%2 ? ' ' : 'w';
    long_line[sizeof long_line-1]=0;
    assert(jv_speak_start(e,long_line,LG_EN,NULL,NULL,1,0,50,105,99));
    assert(e->speak.events[e->speak.count-1].last==sizeof long_line-2);
    jv_destroy(e);
}

/* Automate during two held notes. Each voice owns its tap histories and
 * ramps, including the return to the exact zero setting. */
static void colour_automation(void)
{
    jv_engine *e=jv_create();
    assert(e);
    jv_control(e, JV_CTRL_VTRX, jv_vtrx_normalized(JV_VTRX_SV02));
    jv_text(e, "ah ah", LG_EN);
    jv_note_on(e,0,42,100,0,1);
    jv_note_on(e,0,49,100,0,2);
    float out[CTL];
    for(int b=0;b<160;++b)jv_render(e,out);
    for(int j=JV_CTRL_WIRE;j<=JV_CTRL_TICK;++j)jv_control(e,j,1);
    jv_render(e,out);
    for(int k=1;k<=2;++k) {
        assert(e->sv02[k][0].initialized);
        for(int j=0;j<2;++j)assert(e->sv02[k][0].colour_amount[j]>0 && e->sv02[k][0].colour_amount[j]<.2f);
    }
    for(int b=0;b<300;++b) {
        if(b==90)for(int j=JV_CTRL_WIRE;j<=JV_CTRL_TICK;++j)jv_control(e,j,0);
        jv_render(e,out);
        for(int i=0;i<CTL;++i)assert(isfinite(out[i]));
    }
    for(int k=1;k<=2;++k)for(int j=0;j<2;++j)assert(e->sv02[k][0].colour_amount[j]==0);
    jv_destroy(e);
}

static void midi_vowel_attack(void)
{
    for (int old = 0; old <= 1; ++old) {
        jv_engine *e = jv_create();
        jv_set_old_attack_sv02(e, old);
        jv_control(e, JV_CTRL_VTRX, jv_vtrx_normalized(JV_VTRX_SV02));
        jv_control(e, JV_CTRL_SPEECH_RATE, 32./127);
        jv_text(e, "a", LG_DE);
        jv_note_on(e, 0, 60, 100, 0, 1);
        float out[CTL];
        unsigned first = FS;
        for (int b = 0; b < 60; ++b) {
            jv_render(e, out);
            for (int i = 0; i < CTL && first == FS; ++i)
                if (fabsf(out[i]) > 1.e-5f) first = b*CTL+i;
        }
        assert(first < FS/12 && (old ? first > FS/25 : first < FS/100));
        jv_destroy(e);
    }
}

int main(int argc, char **argv)
{
    jv_find_voice_data();
    if (!jv_voice_available(JV_VTRX_SV02)) return 77;
    midi_vowel_attack();
    colour_automation();
    static probe p;
    jv_engine *e = prepare(&p);
    if (argc == 2) {
        p.capture = fopen(argv[1], "wb");
        assert(p.capture);
    }
    double levels[64];
    for (int code = 0; code < 64; ++code) {
        levels[code] = hold(&p, code, 0, -1, 0);
        if (code == SC02_HFC) {
            /* The gate step rings out after closure. Check the settled floor. */
            for (int i = HOLD - FS / 100; i < HOLD; ++i)
                assert(fabsf(p.buffer[i]) < 1e-6f);
        }
        if (code == SC02_THV) {
            double high = band_fraction(p.buffer + START, 4000, 20000);
            printf("THV above 4 kHz / 20 Hz to 20 kHz %.3f%%\n", 100 * high);
            assert(high > .05 && high < .08);
        }
    }
    assert(levels[SC02_HF] > 0 && levels[SC02_HFC] < .005 * levels[SC02_HF]);
    const uint8_t sequence[] = {SC02_AH, SC02_S, SC02_AH, SC02_HF, SC02_AH, SC02_HFC,
                                SC02_AH, SC02_T, SC02_AH, SC02_S,  SC02_T,  SC02_AH};
    for (unsigned i = 0; i < NELEM(sequence); ++i) {
        int code = sequence[i];
        double power = hold(&p, code, 0, -1, 0);
        if (code == SC02_HF || code == SC02_S) {
            double db = 10 * log10(power / levels[SC02_AH]);
            printf("AH to %s %.2f dB (unweighted RMS)\n", code == SC02_S ? "S" : "HF", db);
            assert(fabs(db - (code == SC02_S ? -19 : -23)) < 2);
        }
        if (code == SC02_T || code == SC02_HFC)
            assert(p.chip.pw3 && p.chip.amp_count < 2);
        if (code == SC02_AH)
            assert(!p.chip.pw3 && p.chip.amp_count == 15 && power > 0);
    }
    const uint8_t vowels[] = {SC02_LF, SC02_OU, SC02_E, SC02_AY};
    for (unsigned i = 0; i < NELEM(vowels); ++i)
        assert(hold(&p, vowels[i], 1, -1, 0) > 0);

    /* Change one ROM DAC, with the same source phase and noise state each time. */
    const int mutations[][3] = {{SC02_SCH, 6, 9}, {SC02_SCH, 6, 6}, {SC02_SCH, 6, 0},
                                {SC02_M, 5, 15},  {SC02_M, 5, 10},  {SC02_M, 5, 0}};
    double measured[NELEM(mutations)];
    for (unsigned i = 0; i < NELEM(mutations); ++i) {
        memset(&p.chip, 0, sizeof p.chip);
        p.oscillator.history.phase = 0;
        measured[i] = hold(&p, mutations[i][0], 0, mutations[i][1], mutations[i][2]);
    }
    assert(measured[2] == 0 && measured[5] == 0);
    double sch_delta = 10 * log10(measured[0] / measured[1]);
    double m_delta = 10 * log10(measured[3] / measured[4]);
    printf("SCH FA 9/6 %.3f dB, M VA 15/10 %.3f dB\n", sch_delta, m_delta);
    assert(fabs(sch_delta - 20 * log10(2430. / 1580)) < .05);
    assert(fabs(m_delta - 20 * log10(3320. / 2230)) < .01);

    /* Compare routes after a common vowel, independent of ROM sweep order. */
    const uint8_t pairs[] = {SC02_S, SC02_SCH, SC02_TH, SC02_THV, SC02_Z, SC02_J};
    for (unsigned i = 0; i < NELEM(pairs); ++i) {
        hold(&p, SC02_AH, 0, -1, 0);
        assert(hold(&p, pairs[i], 0, -1, 0) > 0);
        assert(p.chip.early == (pairs[i] == SC02_SCH || pairs[i] == SC02_J));
        if (pairs[i] == SC02_S) {
            double band = band_fraction(p.buffer + START, 4000, 9000);
            printf("S power in 4-9 kHz %.1f%%\n",100*band);
            assert(band > .70 && band < .92);
            /* Mockingboard S and the Phasor K -> S -> EH capture both
             * attenuate the upper skirt while retaining the 5 kHz peak. */
            double skirt = band_fraction(p.buffer + START, 6000, 9000)
                         / band_fraction(p.buffer + START, 1000, 9000);
            assert(skirt < .06);
        } else if (pairs[i] == SC02_TH) {
            double band = band_fraction(p.buffer + START, 1000, 9000);
            double skirt = band_fraction(p.buffer + START, 6000, 9000) / band;
            double peak = band_fraction(p.buffer + START, 4000, 5500) / band;
            /* The board has a peak just below 5 kHz and very little upper skirt. */
            assert(skirt > .001 && skirt < .04 && peak > .45);
        } else if (pairs[i] == SC02_SCH) {
            /* Regression for the F5 edge input. Without it the 4-6 kHz
             * shoulder falls below 1% on this AH -> SCH probe. */
            double shoulder = band_fraction(p.buffer + START, 4000, 6000);
            double body = band_fraction(p.buffer + START, 2500, 4000);
            printf("SCH power in 2.5-4 / 4-6 kHz %.2f%% / %.2f%%\n",
                   100 * body, 100 * shoulder);
            assert(shoulder > .015 && body > shoulder);
        }
    }
    if (p.capture)
        assert(fclose(p.capture) == 0);
    p.capture = NULL;
    high_track(&p.chip);
    /* Same Z code, two reader routes. A V retains FRIC1 across the Z strobe. */
    p.reader=1;
    hold(&p, SC02_AH, 0, -1, 0);
    hold(&p, SC02_Z, 0, -1, 0);
    assert(!p.chip.early && p.chip.field[SC02_VA].target == 3);
    hold(&p, SC02_AH, 0, -1, 0);
    hold(&p, SC02_V, 0, -1, 0);
    hold(&p, SC02_Z, 0, -1, 0);
    assert(p.chip.early && p.chip.field[SC02_VA].target == 2);
    jv_destroy(e);
    t_release();
    external_stereo();
    nasal_to_vowel();
    ordinary_dictionary();
    german_stop_timing();
    ts_to_labial();
    voiced_d_attack("drei", 36, 1.f);
    voiced_d_attack("da", 43, .9f);
    voiced_d_attack("die", 55, 1.f);
    german_vier();
    english_ts_coda("robots", 2);
    english_ts_coda("cats", 1);
    t_to_vowel("ton", LG_DE, 32. / 127);
    t_to_vowel("tea", LG_EN, 32. / 127);
    t_to_vowel("tea", LG_EN, .65);
    manual_the();
    return 0;
}
