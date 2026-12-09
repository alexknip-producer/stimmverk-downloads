/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once

/* Slot zero reads lyrics. Each playable slot can hand a release to the tail pool. */
enum { JV_MAX_VOICES = 64, NTRK = 1 + 2 * JV_MAX_VOICES };
#define NELEM(a) (sizeof(a) / sizeof((a)[0]))

typedef struct {
    int language, articulation, shift, buzz, breath, resonance;
    int consonant_duration; /* 64 units per nominal duration */
} voice_settings;

typedef struct {
    uint32_t phase;
    int32_t poles[5][2];
    int32_t source_lowpass;
    int8_t jitter;
} voice_history;

typedef struct {
    uint8_t note, vel, active, gate;
    uint32_t age;
    int32_t env_out;
    voice_history history;
} voice_t;

typedef struct {
    int64_t input;
    int32_t b, c;
} tract_resonator;

typedef struct {
    tract_resonator pole;
    unsigned frequency16, bandwidth16;
} tract_pole_cache;

typedef struct {
    voice_settings settings;
    voice_t voice;
    int midi_channel;
    tract_pole_cache formants[5];
} voice_slot;

typedef struct { float lower, upper, fifth; } jv_divide_levels;

typedef struct {
    uint32_t inc;
    int32_t pitch16, amp0, amp1, shape;
    float output_nyquist;
    int flat_pitch;
    unsigned unison_layers;
    const float *release_drive;
    const jv_divide_levels *divide; /* NULL once all three intervals are silent. */
} vmod_t;

static JV_TLS voice_slot *trk;
