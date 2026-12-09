# Stimmverk source

STIMMOTOR is Stimmverk’s desktop synthesis and articulation architecture. It
runs the VOICE, VT06, VT06HF, SV01 and SV02 models. VOICE retains formant
calibrations, articulation algorithms and language data from JIANT’s VOICE
engine, with roots in Felucca by Hügelton Instruments. The historical pin is

- Repository: https://github.com/juanjiant-bit/JIANT
- Preview pin: `web/PREVIEW` in upstream main
- Commit: `4815517085a828e5261f8d4125292adb24962ee7`
- Version: V10.7.16
- Source: `firmware/src/eng_formant.c`, `sing.c`, `sing_ext.c`, `dsp.c`, `core.h`
- Language tables: `tools/gen_lyrics.py`, `tools/lyrics/`
- Russian transliteration: `lyricText()` in upstream `web/editor.html`

Stimmotor owns the desktop voice slots, parameter defaults, oscillator and resonator
histories, DSP lookup curves and empty-line phrase reader. MIDI, SPEAK and
VS-6 editor repeats use the stop timing in `StopArticulation.h`. VOICE, Divide
and chip Edge use the pulse generator in `GlottalPulse.h`. Its open quotient,
sine lobes and closure correction preserve the original excitation calibration.
The five VOICE resonators use Stimmotor's `VocalTract.h` for their block
coefficients, Q30 cascade and oral formant bypass ramps. The section radius
follows the calibrated exponential bandwidth law at 44.1 kHz. The quantized
half-angle, formant frequencies and widths, F1 pitch floor, and F4 noise
injection preserve the existing acoustic calibration.
`VoiceExcitation.h` mixes the glottal pulse, external carrier, aspiration and
frication, and advances the noise generator and pitch jitter through release.
`VoiceOutput.h` applies the mouth presence filter, soft knee and note envelope.
Both retain the VOICE gain calibration. Shared Carrier/PWM and Divide processing
lives in `VoiceCarrier.h`. The formant tuning table is generated from equal
temperament with the original interpolation between semitones.
`FormantTransition.h` advances both smoothing stages for F1–F3 in Hz and
retains the glide coefficient per voice while its controls are steady. The
syllable colour, onset targets and integer rounding follow the existing calibration.
`PhonemeTargets.h` resolves the oral and noise targets for the current phone.
`PhonemeClock.h` times each stage, holds the nucleus and opens the coda on
key release. `NoteSyllable.h` handles pending codas on a new note and
sustains the previous nucleus on a dash. The reader still supplies the
language-specific durations. Note playback, the editor and SPEAK share the
bounded marked-phone decoder. The consonant timing calculation shares the
same note-spacing scale for the knob and lyric speed markers.
The formant calibration, phoneme inventory, word banks and parts of the
articulation and pronunciation logic still derive from the preview above.

The [five-formant reference](reference/stimmotor/voice-tract-c18eb80.csv)
records the VOICE block after 140 blocks of a held `a` (Spanish, MIDI 60,
velocity 100, seed 314) at 44.1 kHz on `c18eb80`. Each section uses feedback
`b*y[n-1] + c*y[n-2]` and input gain `1-b-c` in Q30. The oral sections blend
their filtered output with the dry input using the recorded Q15 weights.
The cascade runs F1, F2, F3, F5, F4.

| Desktop source | Role |
| --- | --- |
| `vst3/src/engine/VoiceSlot.h` | Per-note controls and render history |
| `vst3/tools/gen_voice_curves.py` | Regenerates the checked-in sine, tuning, release and soft-knee curves |
| `dictionaries/`, `vst3/src/engine/LyricData.h` and `PhraseWords.h` | Pronunciations, stable phoneme IDs and phrase vocabulary |
| `vst3/src/engine/FrenchReader.h` | French letter-to-phoneme fallback for normalized editor spellings |
| `vst3/src/engine/GermanReader.h` | German letter-to-phoneme fallback for words and consonant tokens |
| `vst3/src/engine/Articulation.h` and `LanguageRules.h` | Phoneme timing, acoustic targets and pronunciation rules |

The [migration base](https://github.com/alexknip-producer/Stimmverk/tree/cb9e9a29a9e39271dddee46ba687f295fdacff99)
preserves the original firmware snapshots and table generators. The original
Russian profile CSV inputs are in `vst3/reference/0.9.25/`.

Stimmverk additions are GPL-3.0-only, like the upstream firmware. Copyright notices
are preserved in the editable desktop sources under `vst3/src/engine/`. CMUdict retains its BSD notice; see
`LICENSES/BSD-2-Clause-CMUdict.txt`. The VST3 SDK is separately MIT licensed and
is not vendored; build against the SDK commit in BUILDING.md.

The experimental editor uses Steinberg's VSTGUI from that SDK checkout.
VSTGUI has its own BSD-style licence (`vstgui4/LICENSE` in the checkout),
which accompanies binary distributions that include it.

The desktop adapter uses independent articulation for up to 64 primary voices, a desktop
envelope, linear voice summation and a manual master gain. STIMMOTOR implements its own desktop signal chain. Firmware reverb, delay, modulation and
hardware interfaces are not linked into the plugin.

Stimmverk's Russian consonant/vowel profiles and contextual reader are desktop
adaptations. The desktop Russian reader in `RussianReader.h` decodes editor
spellings and marks syllable boundaries directly in the word buffer. Its
output uses the existing phoneme IDs, dictionary stress and vowel profiles.
Standalone consonants and phoneme stepping run in the common
articulation engine.

Squash vendors the independent OTT-style DSP core by Rui-727 (MIT), commit
`312e32c7d77122c083b27b64040990a50107df47`; its license is in
`vst3/third_party/ott/LICENSE`. Stimmverk changes its attack to 1 ms and RMS
detector time to 0.5 ms for quicker transient control. It is not Xfer OTT.

## VTRX instruments

The models use Stimmverk's MIDI pitch, lyric timing, envelopes and polyphony.
Each voice and each external-input channel has independent filter history.
The host exposes Off, VT06 (VS-6), VT06HF (the Stimmverk wideband variant), SV01 (SC-01) and SV02 (SC-02) on parameter 49. The retired
binary switch used ID 32. Version 15 plugin states load in ordinary voice mode.

* VS-6 follows Richard Gagnon's US3908085A, Fig. 2, with three movable and
  two fixed poles in series, nasal coupling and frication entering at F2 and
  F5. Pole widths, gains, oscillator shape and the four-bit target grid are
  musical approximations. Targets come from Stimmverk articulation. The
  glottal source models closure and return with fixed time constants. The
  frication source limits sustained sibilants and final stop bursts, with
  separate resonators for nasal coupling and noise. The source balance
  was compared with the supplied `meinedam` recording and MIDI. The F1 and F3
  frequency ranges, F1 bandwidth and formant slew were also fitted to the
  supplied `12345678.wav` noise recording using `einszwei.mid` and the
  `vs6noiz` preset. The supplied noise-excited English and German phrases
  from “Uranium” informed the note-driven K release, the decay of T into
  a vowel, English /eɪ/ and German A and L targets. Both VS-6 profiles use
  these estimated targets and the same pronunciation dictionary. The German
  count in `einszwei.flac` supplied the offglides in *eins*, *zwei* and
  *drei*, and the rounded vowel in *fünf*. In *zwei* and *drei* the rise
  of F2 from 1.4 to 1.85 kHz takes about 10–20 ms. The entries in
  the `VT06` rows of `dictionaries/english.tsv` and `dictionaries/german.tsv` use Stimmverk phones and estimated tract codes.
  The descending count in `vier drei vs6.flac` places the sung *vier*
  transition from about 2.24 to 1.47 kHz in F2 around 0.53–0.63 s.
  The voiced R in *drei*, the hiss in *zwei* and the N before final S in
  *eins* informed the note-driven timing rules for both VS-6 profiles.
  VT06HF retains its wideband excitation and linear output at neutral Edge (50%). The VS-6 manual
  describes 6-bit phones and two inflection bits. Stimmverk uses
  continuous MIDI pitch. [Patent](https://patents.google.com/patent/US3908085A/en)
  · [VS-6 manual](https://bitsavers.trailing-edge.com/pdf/federalScrewWorks/VS6/Votrax_VS-6.pdf)
  · [KRM-I vowel measurements, English codas and dry reference renders](../docs/vt06-krm/README.md)
* SC-01 decodes the external 512-byte SC-01 ROM in memory,
  CRC32 528d1c57, SHA-1 268b5884dce04e49e2376df3e2dc82e852b708c1.
  SV01 uses a 720 kHz master clock divided by 36 for the digital controls.
  VD delays the frication amplitude and CLD delays voicing and the closure
  switch. The noise routing and formant registers interpolate on a separate
  clock. A pitch counter latches the resulting DAC codes. The 15-bit noise
  source feeds a dedicated F2 injection filter and a second input before
  F4. Closure attenuates their combined output after F4. These mechanisms
  follow Olivier Galibert's reverse engineering in MAME. Its BSD-3-Clause
  notice is in `LICENSES/BSD-3-Clause-MAME-Votrax.txt`.
  [MAME source used for comparison](https://github.com/decuser/v6vtvs/blob/34a676f912184f4950999ff6a02fd2dafe744883/typentalk/mame/votrax.cpp)
  · [Original SC-01 data sheet](https://www.bitsavers.org/pdf/federalScrewWorks/Votrax_SC-01_Phoneme_Speech_Synthesizer_Data_Sheet_1980.pdf)

  The 1981 dictionary gives 05=A2, 06=A1 and the English T+CH and D+J
  sequences. The Wizard of Wor transcriptions use the opposite A1/A2 labels.
  SV01 reads their numeric port bytes, including bits 6–7 for inflection.
  SPEAK schedules literal writes from the decoded ROM duration at the model
  clock. The game tables establish write order. Hardware strobe times and
  sample-aligned audio for those writes are unknown.
  [Votrax Phoneme Dictionary](https://downloads.reactivemicro.com/Electronics/Speech/SC-01%20Dictionary.pdf)
  · [Wizard of Wor command tables](https://www.geocities.ws/mot505/wowsnd.cpp.txt)

  Stimmverk plays the ladder and the frication gate at musical pitch.
  A new keyboard vowel starts with its voicing already set. If the reader
  gives a phone less than its native duration, its 16 timing intervals fit
  that window. The noise clock and amplitude interpolation keep their native
  rates. Slew scales the slow formant and routing clock. The vowel pole
  frequencies use Casso's SC-01A estimates. Pole widths, relative noise
  drive and output coloration remain Stimmverk approximations. The musical
  reader uses PA0 to open a stop at its release. The output switch follows
  tract differentiation. German and Russian coronal rhotics move the chip's
  own formant registers and follow the singer's tongue-contact envelope.
* SV02 implements an independent SSI-263A voice in Stimmverk. Its 64 rows
  come from the active bytes of the external `ssi263a.bin`. The dump's origin is
  unknown. A Phasor Rev E capture of two production SSI263AP chips supports
  its 16 amplitude differences from Robert Elmer's optical SSI-263P read.
  The C implementation was written for Stimmverk. The raw table has the
  provenance described in the ROM comparison.
  [ROM format, revisions and measurement](https://github.com/hasseily/appletini-one/blob/8473af3a763c56f16138368d41b43b78a7c3bf01/docs/SSI263_SC02_ROM_FORMAT.md)
  · [Casso optical extraction](https://github.com/relmer/Casso/tree/c2f66ae673e0f672083bf414bff52f4e30ecca29/specs/024-mockingboard-speech/rom-extraction)

  The pulse and noise sources, transition counters, closure and two frication
  injection points follow Kevin Horton's archived prototype drawings. The
  digital filter centres use SSI-263 audio fits and prototype capacitances.
  The noise drive and coupling were calibrated against the published AP level
  and spectral comparisons. The audit records the settings, scope and remaining
  acoustic assumptions.
  [Prototype drawings](https://github.com/hasseily/appletini-one/tree/502ae04f68f04e23ce04abaaf0d44990c71e763a/schematics/sc02_prototype)
  · [Formant fits](https://github.com/tgeczy/ssi263-speech/blob/03ea9ee3a3a4317095b0ea4696d59fcb1f515779/src/ssi263/params.py#L119-L176)
  · [Physical captures](https://github.com/hasseily/appletini-one/blob/8473af3a763c56f16138368d41b43b78a7c3bf01/docs/SSI263_CAPTURE_COMPARISON.md)
  · [Stimmverk SV02 audit](SV02-AUDIT.ru.md)
  · [v0.21 comparison and reader measurements](SV02_SSI263_REVIEW.md)

See [component and data notices](../THIRD_PARTY_NOTICES.md).

## Russian pronunciation dictionary

The 2,000 Russian word forms in `dictionaries/russian.tsv` come from the
supplied Stimmverk Russian pack, based on Aleksei Viunik's MIT-licensed
[Russian word list](https://github.com/AlekseiViunik/frequently-used-russian-words).
See `LICENSES/MIT-Russian-wordlist.txt`. Entries use the RU text editor's
transliteration and are sorted by key. A reading changes only that word's
spelling for the existing Russian phoneme rules. The stress column retains
hand-curated, single-vowel and ё annotations. Zero leaves stress to the reader.
The pack also supplies a reading for скучно outside the 2,000-word list.
Stimmverk adds the stress for необъятный and its spelling variant необьятный.
Machine estimates and draft phoneme strings are excluded from playback.
