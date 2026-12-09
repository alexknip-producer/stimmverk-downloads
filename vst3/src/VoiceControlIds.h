/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

/* Speech Rate is a duration percentage in both the UI and the phrase clock. */
static inline double jv_speech_duration_percent(double normalized)
{
    double rank=normalized*127.;
    return rank<32 ? 10+rank*90/32 : 100+(rank-32)*500/95;
}

/* Stored in plugin state. VoiceParameters.h maps indices to host parameter IDs. */
enum jv_control_id {
    JV_CTRL_SPEECH_RATE = 0,
    JV_CTRL_SHIFT = 1,
    JV_CTRL_RESONANCE = 2,
    JV_CTRL_BREATH = 3,
    JV_CTRL_BUZZ = 4,
    JV_CTRL_ARTIC = 5,
    JV_CTRL_IMAGE = 6,
    JV_CTRL_DETUNE = 7,
    JV_CTRL_UNISON = 8,
    JV_CTRL_VOICES = 9,
    JV_CTRL_EXT_INPUT = 10,
    JV_CTRL_UNISON2 = 11,
    JV_CTRL_RELEASE = 12,
    JV_CTRL_PITCH_BEND_RANGE = 13,
    JV_CTRL_MASTER_VOLUME = 14,
    JV_CTRL_FORMANT_TRACK = 15,
    JV_CTRL_MOD_DEPTH = 16,
    JV_CTRL_MOD_RATE = 17,
    JV_CTRL_MONO = 18,
    JV_CTRL_SMEAR = 19,
    JV_CTRL_NEWSPEAK = 20,
    JV_CTRL_PHONEME_GLIDE = 21,
    JV_CTRL_VTRX = 22,
    JV_CTRL_GRAIN = 23,
    JV_CTRL_GLIDE = 24,
    JV_CTRL_SWARM = 25,
    JV_CTRL_GLIDE_DIRECTION = 26,
    JV_CTRL_MOD_DECOUPLE = 27,
    JV_CTRL_VELO = 28,
    JV_CTRL_SUB = 29,
    JV_CTRL_ZERFALL = 30,
    JV_CTRL_BLOOM = 31,
    JV_CTRL_SQUASH = 32,
    JV_CTRL_CHORDS = 33,
    JV_CTRL_CARRIER = 34,
    JV_CTRL_DIVIDE = 35,
    JV_CTRL_CHOIR = 36,
    JV_CTRL_HISS = 37,
    JV_CTRL_UNISON3 = 38,
    JV_CTRL_TIGHT = 39,
    JV_CTRL_LEGATO = 40,
    JV_CTRL_RETIRED_DICTIONARY = 41, /* reserved in v25+ presets */
    JV_CTRL_WIRE = 42,
    JV_CTRL_UNISON_MODELS = 43,
    JV_CTRL_TICK = 45, /* slot 44 is reserved */
    JV_CONTROL_COUNT,
};

/* Placing HF between VT06 and SV01 keeps all four old normalized selector
 * positions mapped to their original models. */
enum jv_vtrx_profile {
    JV_VTRX_OFF, JV_VTRX_VT06, JV_VTRX_VT06HF, JV_VTRX_SV01, JV_VTRX_SV02,
    JV_VTRX_COUNT
};
static inline int jv_vtrx_index(double n) {
    if (!(n > 0)) return JV_VTRX_OFF;
    if (n >= 1) return JV_VTRX_COUNT-1;
    return (int)(n*(JV_VTRX_COUNT-1)+.5);
}
static inline double jv_vtrx_normalized(int profile) {
    return (double)profile/(JV_VTRX_COUNT-1);
}

static inline int jv_is_vs6(int profile) {
    return profile == JV_VTRX_VT06 || profile == JV_VTRX_VT06HF;
}
/* Linear dB scales. VS-6 has a -6 dB midpoint and +12 dB maximum. */
static inline double jv_osc_gain_db(int profile, double n) {
    if (jv_is_vs6(profile)) return 36*n-24;
    return 24*n-12;
}
static inline double jv_osc_gain_normalized(int profile, double db) {
    if (jv_is_vs6(profile)) return (db+24)/36;
    return (db+12)/24;
}

/* Thirteen menu positions: 1 through 12 semitones, then 24. */
static inline int jv_bend_range(double normalized) {
    int index = (int)(normalized * 12 + .5);
    if (index < 0) index = 0;
    if (index > 12) index = 12;
    return index == 12 ? 24 : index + 1;
}
