/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "Modulation.h"
#include "VoiceControlIds.h"
#ifdef __cplusplus
extern "C" {
#endif
enum { JV_BLOCK = 64, JV_SAMPLE_RATE = 44100 };
typedef struct jv_engine jv_engine;
jv_engine *jv_create(void);
void jv_destroy(jv_engine *);
void jv_reset(jv_engine *);
void jv_output_rate(jv_engine *, double hz); /* playback bandwidth; DSP runs at JV_SAMPLE_RATE */
void jv_seed(jv_engine *, unsigned seed);
void jv_bend(jv_engine *, int channel, double bipolar);
void jv_mod_wheel(jv_engine *, int channel, double normalized);
void jv_mod_configure(jv_engine *, const jv_mod_config *);
void jv_mod_tempo(jv_engine *, double bpm);
void jv_mod_expression(jv_engine *, int channel, double normalized);
void jv_mod_aftertouch(jv_engine *, int channel, double normalized);
void jv_mod_poly_pressure(jv_engine *, int channel, int pitch, int note_id, double normalized);
void jv_sustain(jv_engine *, int channel, double normalized);
/* UI-thread conversion operates only on the supplied line and settings. */
enum { JV_PHONEMES_MANUAL=1, JV_PHONEMES_STATE_V27=2 };
int jv_next_phonemes(const char *text, const unsigned char *languages, int language,
                     int model, int flags, unsigned *at,
                     unsigned *first, unsigned *last, char *out, unsigned capacity);
typedef struct { unsigned start, length; } jv_phoneme_range;
int jv_pack_phonemes_checked(const char *text, unsigned length, int model, char *out, unsigned capacity,
                            jv_phoneme_range *unknown);
int jv_pack_phonemes(const char *text, unsigned length, int model, char *out, unsigned capacity);
void jv_text(jv_engine *, const char *utf8, int language);
void jv_text_languages(jv_engine *, const char *text, int language, const unsigned char *languages,const unsigned short *speeds);
void jv_retarget_languages(jv_engine *,const char *oldText,const char *newText,int language,const unsigned char *languages,const unsigned short *speeds,const unsigned short *positions);
int jv_current_language(jv_engine *);
int jv_line_finished(jv_engine *);
int jv_held_notes(jv_engine *);
/* index: CONS rank, SHIFT, Q, BREATH, BUZZ, ARTIC; value normalized 0..1. */
void jv_set_old_attack_sv02(jv_engine *, int enabled);
void jv_restore_voice_settings(jv_engine *);
void jv_enforce_voice_policy(jv_engine *,int index);
void jv_control(jv_engine *, int index, double value);
int jv_legato_note(jv_engine *, int channel, int *source_pitch, int *source_id,
                   int split, int pitch, int id, int velocity, int chord);
void jv_note_on(jv_engine *, int channel, int note, int velocity, int chord, int note_id);
void jv_split_note_on(jv_engine *, int note, int velocity, int chord, int note_id, int layers, int mono);
void jv_split_revoice(jv_engine *, int note_id, const unsigned char *notes, int count, int layers);
void jv_split_release(jv_engine *, int note_id);
void jv_split_stop(jv_engine *);
void jv_transport_stop(jv_engine *);
/* Advance the articulation of all physically held notes without retriggering. */
void jv_follow(jv_engine *);
int jv_follow_at_end(jv_engine *);
int jv_chords_joining(jv_engine *);
void jv_follow_new_line(jv_engine *);
void jv_note_off(jv_engine *, int channel, int note, int note_id);
typedef struct jv_speak_score jv_speak_score;
jv_speak_score *jv_speak_prepare(const char *text, int language, const unsigned char *languages,
                                 const unsigned short *speeds, int model);
void jv_speak_free(jv_speak_score *);
int jv_speak_play(jv_engine *, const jv_speak_score *, int human, double rate,
                  int channel, int note, int velocity, int note_id);
/* Offline render helper. Snapshot the line using the selected model and its inline model and carrier tags. */
int jv_speak_start(jv_engine *, const char *text, int language,
                   const unsigned char *languages, const unsigned short *speeds,
                   double rate, int channel, int note, int velocity, int note_id);
int jv_speak_at_line_end(const jv_engine *);
void jv_speak_continue(jv_engine *, const jv_speak_score *, double rate);
void jv_speak_stop(jv_engine *);
void jv_speak_revoice(jv_engine *, const unsigned char *notes, int count, int layers);
int jv_speak_span(jv_engine *, unsigned *first, unsigned *last, unsigned *language);
void jv_panic(jv_engine *);
void jv_render(jv_engine *, float *out64);
void jv_render_stereo(jv_engine *, float *left64, float *right64);
void jv_render_input(jv_engine *, const float *inputLeft64, const float *inputRight64, float *left64, float *right64);
/* The host bridge supplies both input ranges after independent resampling. */
void jv_render_carriers(jv_engine *, const float *left64, const float *right64,
                        const float *hfLeft64, const float *hfRight64, float *outLeft64, float *outRight64);
int jv_active(jv_engine *);
unsigned jv_position(jv_engine *);
/* Byte range in the transliterated line for the latest triggered word. */
int jv_word_span(jv_engine *, unsigned *start, unsigned *end);
#ifdef __cplusplus
}
#endif
