/* SPDX-License-Identifier: GPL-3.0-only */
struct jv_mono_key { uint32_t age; int id; uint8_t channel, note, velocity; };
enum {
    JV_CHOIR_MAX_DELAY_MS = 300,
    /* One event per control block, plus room for enqueue before delivery. */
    JV_CHOIR_EVENTS = JV_CHOIR_MAX_DELAY_MS * FS / (1000 * CTL) + 2
};
struct jv_choir_event { sing_t state; uint32_t due; };
struct jv_choir_voice {
    sing_t audible, previous;
    formant_transition smooth;
    struct jv_choir_event events[JV_CHOIR_EVENTS];
    uint32_t age, rng;
    uint16_t head, count;
    float offset;
    uint8_t initialized;
};
struct jv_unison_voice {
    uint8_t base_model; /* model index + 1, or zero outside mixed unison */
    uint8_t layer;
};
struct jv_render_route {
    uint8_t model, external; /* effective model + 1 (zero until first render) and carrier */
    jv_lyric_route tags;
    uint8_t eq_faded; /* the equalized voice reached silence in the preceding block */
};
/* A stolen voice belongs to the bus it last reached, including lyric overrides. */
enum jv_mix_bus { JV_BUS_DRY, JV_BUS_VT06, JV_BUS_HF, JV_BUS_COUNT };
enum { JV_STEAL_FRAMES = 132, JV_STEAL_BLOCKS = (JV_STEAL_FRAMES + CTL-1)/CTL };
struct jv_stereo { float l, r; };
struct jv_voice_end {
    struct jv_stereo samples[2];
    uint8_t bus; /* bus + 1, zero until this voice contributes a block */
};
struct jv_steal_fade {
    struct jv_stereo level[JV_STEAL_BLOCKS], slope[JV_STEAL_BLOCKS];
    unsigned blocks;
};
struct jv_engine {
    int settings_modulated;
    voice_slot tracks[NTRK];
    jv_speak_plan speak;
    int speak_human;
    uint8_t old_attack_sv02;
    int speak_trigger_channel, speak_trigger_note, speak_trigger_id;
    float speak_pitch, speak_gain;
    uint8_t speak_voice[NTRK], speak_pause[NTRK], speak_starting;
    struct jv_render_route rendered[NTRK];
    struct jv_voice_end voice_end[NTRK];
    struct jv_steal_fade steal_fades[JV_BUS_COUNT];
    float steal_window[JV_STEAL_FRAMES], steal_slope_window[JV_STEAL_FRAMES];
    vtrx_voice votrax[NTRK][2];
    vt06hf_eq_history vt06_eq[2];
    uint8_t vt06_eq_active;
    vt06hf_eq_history vt06hf_eq[2][5];
    uint8_t vt06hf_eq_active;
    sc02_voice sv02[NTRK][2];
    char state_lyr_txt[NTRK][LYR_LEN];
    uint8_t state_lyr_gen[NTRK];
    sing_t state_sing[NTRK];
    formant_transition state_sing_x[NTRK];
    sing_io_t state_sing_io[NTRK];
    sw_t state_sing_w[NTRK];
    int32_t noise;
    uint32_t age;
    int ids[NTRK];
    uint8_t lyric_languages[NTRK][JV_LYRIC_BYTES];
    uint16_t lyric_speeds[NTRK][JV_LYRIC_BYTES];
    uint8_t sustain[16], key_down[NTRK];
    uint16_t choir_release_blocks[NTRK];
    struct jv_mono_key external_keys[128];
    struct jv_mono_key pitch_keys[128];
    uint32_t pitch_key_age;
    int split_layers;
    uint8_t split_muted[NTRK];
    float split_gain[NTRK];
    double controls[JV_CONTROL_COUNT];
    double bend[16], bend_target[16];
    double mod_wheel[16], mod_target[16], mod_phase;
    double lfo_shared_phase[JV_MOD_LFOS];
    jv_mod_config modulation;
    jv_mod_voice mod_voice[NTRK];
    double mod_pitch[NTRK], voice_mod_phase[NTRK];
    float mod_level_current[NTRK];
    double expression[16], aftertouch[16], mod_tempo;
    float poly_pressure[NTRK];
    uint8_t route_count, gain_route_count;
    uint8_t routes[JV_MOD_SLOTS], gain_routes[JV_MOD_SLOTS];
    double mod_offset[NTRK];
    float matrix_parameter_offsets[NTRK][JV_MOD_PARAMETERS], matrix_global_offsets[2];
    float matrix_global_sources[JV_MS_COUNT];
    float lfo3_track_smooth[NTRK];
    float ring_depth_current[NTRK], ring_held[NTRK];
    uint32_t ring_rng[NTRK];
    uint32_t noise_seed;
    float output_nyquist;
    uint32_t choir_clock;
    struct jv_choir_voice choir[1 + JV_MAX_VOICES];
    ott_dsp_t *squash_left, *squash_right;
    float unison_voice_gain[NTRK];
    struct jv_unison_voice unison_model[NTRK];
    uint8_t unison_layers[NTRK]; /* allocated layers of this note, including its tail */
    uint8_t squash_active;
    jv_grain_state grain[NTRK];
    jv_divide_state divide[NTRK];
    float zerfall_smooth[NTRK];
    float choir_timbre[NTRK][4], choir_timbre_amount[NTRK];
    float carrier_shape[NTRK], pwm_smooth[NTRK], hiss_smooth[NTRK];
    float edge_low_state[NTRK][2], edge_presence_state[NTRK][2], edge_low_mix[NTRK], edge_clip_mix[NTRK];
    int16_t fric_freq[NTRK], fric_bandwidth[NTRK];
    float fric_noise_level[NTRK];
    int32_t formant_wet[NTRK][3];
    double glide_from[NTRK], glide_now[NTRK];
    uint32_t glide_elapsed[NTRK], glide_duration[NTRK];
    uint32_t glide_base_duration[NTRK];
    double glide_last[16], glide_sources[16][64];
    uint8_t glide_last_valid[16], glide_source_count[16];
    uint64_t glide_source_used[16];
    uint32_t glide_epoch, glide_group[16];
    voice_history right_history[NTRK];
    int last_slot; /* Upper bound, including tails, trimmed after rendering. */
    float master_gain, mix_gain, global_mod_level, global_ring_depth;
    float external_gain, osc_gain, osc_gain_target, vs6_osc_gain, vs6_osc_gain_target;
    int32_t envelope[NTRK];
    float last_output[2], declick_offset[2];
    unsigned declick_remaining;
    uint8_t declick_pending;
    uint16_t tail_frames[NTRK];
    uint16_t release_level[NTRK], drain_blocks[NTRK];
    uint16_t onset_frames[NTRK];
    uint16_t onset_length[NTRK];
    float detune_position[NTRK], pan_position[NTRK], pan_current[NTRK];
    int8_t octave_offset[NTRK];
    int16_t formant_offset16[NTRK];
};
static void jv_bind(struct jv_engine *e) {
    jv_control_values = e->controls;
    jv_lyric_languages = e->lyric_languages;
    jv_lyric_speeds = e->lyric_speeds;
    trk = e->tracks;
    lyr_txt = e->state_lyr_txt;
    lyr_gen = e->state_lyr_gen;
    sing = e->state_sing;
    sing_x = e->state_sing_x;
    sing_io = e->state_sing_io;
    sing_w = e->state_sing_w;
}
