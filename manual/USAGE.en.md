# Stimmverk · Player’s manual

[Руководство на русском](USAGE.ru.md)

Stimmverk sings the words you type. You can play a melody one syllable at a time, hold a chord under a single vowel, or trigger a whole spoken line from one key. This manual follows the Windows x64 VST3 development build 0.12.19 on the way to 1.0. Names in **bold** appear on the instrument.

[First notes](#first-notes) · [Text and performance](#text-and-performance) · [Voice models](#voice-models) · [Sound controls](#sound-controls) · [Modulation](#modulation) · [External input](#external-input) · [Pronunciation](#pronunciation) · [Saving and troubleshooting](#saving-and-troubleshooting)

## First notes

1. With your DAW closed, extract the Windows ZIP. Copy both folders, `Stimmverk.vst3` and `dictionaries`, directly into `C:\Program Files\Common Files\VST3\`. Keep the VST3 bundle intact. The dictionaries sit beside it.
2. Open your DAW, rescan VST3 instruments if needed, and load **Stimmverk** on an instrument track. Route a MIDI keyboard or a MIDI clip to that track. A new instance starts with **VOICE**, **DE** and the line `pulsare quasare die sonne der mond die sterne`.
3. With **SPEAK** and **EXT INPUT** off, play MIDI note 60 several times. Each attack advances one syllable. Hold the last note to stretch its vowel. Press **RESET** above the lyrics to start the line again.
4. Select **EN** in **LANGUAGE** and replace the first line in **STRINGS** with `we are the robots`. Play five notes. Now click **SPEAK** once and hold a single key. You’ll hear the same words spoken as one phrase. Release the key to stop.

![Stimmverk voice page with the lyric editor above six groups of sound controls](images/voice.png)

## Text and performance

**STRINGS** holds 12 lines of up to 512 characters of ordinary text each. Enter starts a new line. Click a line or its number to select it. **PREV** and **NEXT** change lines. **RESET** rewinds the selected line. The highlight follows the word sent to the synthesizer.

| MIDI note number | What it does |
| --- | --- |
| 0–11 | Selects lines 1–12. Empty lines still have a number. |
| 12 | Advances the phoneme of held notes without striking the keys again. |
| 13 and up | Plays the instrument. Note 60 is a convenient place to start. |

Octave labels vary between DAWs. Use the MIDI numbers when programming keyswitches. If several notes start at the same sample, their chord shares one syllable. **CHORDS** also lets you add notes later. Red repeats the current syllable on the added note. Blue joins the sound at its current phoneme. Release the chord before starting the next syllable.

Click **SPEAK** to cycle through four ways of reading the selected line.

| Lamp | How to play |
| --- | --- |
| Off | Each note plays a syllable. Your playing sets its rhythm. |
| Red · Human | Hold a key to hear the line with phrase intonation. |
| Blue · Robot | Hold a key to hear the line spoken on the trigger pitch. |
| White · NEWSPEAK | Each note plays one phoneme. Try four notes on `mama` to separate the two consonants and vowels. |

In Human and Robot, releasing the trigger stops the phrase. The next trigger starts at the beginning. When several notes arrive together, the lowest sets the speaking pitch. Try MIDI 45 for a lower register. Turn **Speech Rate** while a phrase plays to change its timing.

**A two-line loop.** Choose **DE**, enter the following on separate lines, select line 1, switch to Robot and hold a key. The first line continues straight into the second. The second waits 200 ms after *drei* and returns to the first after *vier*.

```text
eins zwei =
drei |200 vier =1
```

### Marking a line

| Write | What you hear |
| --- | --- |
| A space | Separates words. SPEAK adds no timed rest for a space. |
| A comma, a standalone dash, or a period | At 100% duration these add 120, 160 or 220 ms in SPEAK. A question mark or exclamation mark takes the same time as a period. |
| `\|` or `\|200` | A rest of 180 ms at 100%, or a fixed 200 ms. Numbered rests go up to 5000 ms. Type the vertical bar itself. |
| `#SR150 eins #SR zwei` | Sets duration to 150% from *eins*, then hands it back to the knob at *zwei*. Values are 10–1000%. This scales phoneme durations in SPEAK and consonant durations in manual play. |
| `/50sieben` | In SPEAK, scales this word to 50% of its current duration. The number touches the word. |
| `=`, `=3` | At the end of a line, continue to the next line or jump to line 3. A trailing `=` on the last filled line wraps to line 1. |
| `-`, `_` | In manual play, a separate hyphen repeats the preceding vowel. An underscore joins parts of a word for pronunciation. |
| `#EN`, `#DE`, `#RU`, `#FR` | Changes language within the line. |
| `#VOICE`, `#VT06`, `#VT06HF`, `#SV01`, `#SV02` | Changes the model for the words or phonemes that follow. |
| `#EXT`, `#INT` | Selects the sidechain or internal carrier. A new line starts from the panel settings. |

## Voice models

Loop the same MIDI part and turn the mouse wheel over **MODEL**. Listen to the consonant at the start of a word and the vowel in the middle of a held note. Right-click the menu to return to VOICE.

| Model | What to listen for |
| --- | --- |
| **VOICE** | The singing formant voice. Hold a vowel and move **Shift** to change the apparent size of the voice while keeping the melody in tune. |
| **VT06** | A five-stage vocal tract based on the Votrax VS-6 design. Try a German count to hear the resonances move between vowels and hiss. |
| **VT06HF** | A wideband variation on VT06 with its own output EQ. Switch between the two on the same phrase to hear the difference in the top end. |
| **SV01** | A model of the Votrax SC-01. It can sing text, play named chip phonemes and read literal SC-01 port bytes. |
| **SV02** | An SSI-263A model. Listen to the release of a plosive into the next vowel. Its phoneme editor also accepts timed chip commands. |

## Sound controls

| Section | Controls |
| --- | --- |
| **SOURCE** | **Carrier** moves from the model’s pulse through square to saw. **Divide** is dry at centre. Moving away introduces a lower octave, with an upper octave towards the left end and a fifth towards the right. **Q** sets formant resonance. **Slew** sets how fast the tract moves from one shape to the next. |
| **VOICE** | **Shift** moves formants by up to an octave either way. **Speech Rate** puts the original duration at centre, longer to the left and shorter to the right. **Detune** spreads pitches. **Count** sets the voice or unison layer budget from 1 to 64. |
| **HISS** | **Breath** adds breath noise. **Clarity** brings out articulation. **Grain** breaks up the consonant noise. **Lisp** shifts the colour of sibilants. |
| **TONE** | **Smear** moves between vowel shapes. **Bloom** spreads formants across voices. **Track** makes formants follow the MIDI pitch. Set it to zero to keep their position fixed. **Zerfall** moves resonances apart in different directions. |
| **ENSEMBLE** | **Image** spreads voices across stereo. **Choir** staggers the articulation of the following voices by up to 300 ms. **Glide** slides between pitches. **Swarm** varies glide time between unison layers. |
| **GENERAL** | **Edge** at 50% gives the model’s reference tone. Turn it up for brightness and saturation. **Release** sets the note tail. **Squash** blends in multiband compression. **Audio Level** adjusts the final output. |

Drag a knob vertically, scroll over it or use the arrow keys on a focused control. Double-click a knob to restore its default. **VELO** enables note velocity. **PITCH BEND** offers ±1 through ±12 semitones and ±24. **GLIDE DIRECTION** selects Both, Up or Down.

**Building a choir.** Start with a held chord and a little **Image**. Click **UNISON** to cycle through a red stack on one note, blue layers shared between held notes, white shared layers with extra room for release tails, then off. Set **Count** to 8, add a little **Detune**, then raise **Choir** until the consonants begin to separate. **SUB** puts layers an octave down. **MONO** keeps one current note. **LEGATO** lets a joined pitch change continue the articulation in syllable mode.

## Modulation

Open **MOD MATRIX →** at the bottom right. Each of the eight rows connects a **Source** to a **Destination** with a bipolar **Amount**. Set a source to **Off** to disable the route. Choose **← VOICE** to return.

![Modulation page showing the routing matrix, three LFOs, two envelopes and Adjust](images/mod-matrix.png)

- **Wheel vibrato.** On a new instance, LFO 1 drives pitch and Mod Wheel drives LFO 1 Amp. Hold a key, raise the wheel and adjust LFO 1 Rate. **Decouple** spreads LFO phases between voices.
- **A slow attack per note.** Route **ENV 1 → Voice Level** at +100%, then raise **Attack**. Each note follows its own ADSR. **Audio Level** acts on the combined output.
- **Ring modulation.** Enable **Audio Rate** for LFO 3, route it to **Audio Level**, then raise Amount. The oscillator spans 20–8000 Hz. **KB Track** makes its frequency follow the keyboard relative to A4.
- **Movement and tuning.** Each LFO offers waveform, rate or tempo sync, amplitude, restart, delay and fade. The two envelopes offer attack, decay, sustain and release. **Adjust** holds transpose, fine formant adjustment, tuning and oscillator gain. VT06, VT06HF and SV02 also offer **Crosstalk**. SV02 adds **Tick**, a trace of its 7.93 kHz clock.

## External input

**To make another synth sing**, send a sustained saw or string sound to Stimmverk’s stereo sidechain. Click **EXT INPUT** once for the red lamp. Send MIDI notes to Stimmverk while the source plays. The outside sound supplies the pitched carrier, and Stimmverk supplies the words, consonant noise and envelopes. Pitch changes for that carrier belong on the source instrument.

**To play chords under one line**, click again for blue **MIDI CH2**. Send the lyric triggers on channel 1 and hold the harmony on channel 2. Change that chord while the syllable sounds. In SPEAK the line keeps its timing when the channel 2 keys are released. The next click returns to the internal single-input setup.

## Pronunciation

The **LANGUAGE** menu offers German, English, Russian and French. Original spelling is stored with the project. Extra text tags select experimental reading rules for Spanish (`#ES`), Japanese in rōmaji (`#JA` or `#JP`), Chinese in pinyin (`#ZH`), Portuguese (`#PT`) and Guarani (`#GN`).

Dictionaries supply model-specific readings, syllables and, where available, stress. Russian has one default reading per written homograph. French accepts accents, elisions and hyphenated numbers. For a particular performance, you can edit the sounds of just one line.

1. Choose the voice model, then click the small **/·/** icon beside the line’s MIDI note. Spaces separate phonemes and `/` starts a syllable.
2. Play the line, edit a phoneme and play it again. A generated line can be switched back to its spelling with the same icon until it has been edited by hand. To replace an edited line with new words, select the whole line and type.
3. The project stores the spelling and separate phoneme edits for each model. `[PH ...]` uses Stimmverk’s shared alphabet, including the extra Russian articulations. SV01 also accepts SC-01 names and SV02 accepts SSI-263 names.

In SV01, enter `[HEX 1C 3B 2A 2B 3B 1E 29 3E]` in a phoneme line to hear *Get ready*. Each pair is one port write. Its low six bits select the phoneme and its high two bits select inflection. Manual mode advances one byte per note. SPEAK times the writes from the chip ROM. A suffix such as `[EH:41]` on SV01 encodes two repetitions with relative durations of four and one. SV02 uses frame counts in strings such as `EH:44`.

## Saving and troubleshooting

The DAW project and host presets store lyrics, selected line, language, model-specific phoneme edits and sound settings. **LOCK** keeps the current lyrics and language when loading a preset. The playback position within a spoken line is temporary. **INIT** resets sound settings while retaining the text and matrix routes, with route amounts at zero. A second click within two seconds restores the previous settings. Shift-click or right-click INIT to recall them later, before another reset.

| Symptom | First thing to check |
| --- | --- |
| The instrument is missing after installation | Check that the DAW supports Windows x64 VST3 instruments. Verify the bundle path and rescan instruments. |
| The keys change lines, but there is no voice | Try MIDI note 60, select a filled line, enable track monitoring as required by the host and switch EXT INPUT off. |
| Only consonants are audible | A red EXT INPUT lamp means the instrument expects sidechain audio. Supply a sustained source or return to internal input. |
| The word sounds different on another computer | Copy the same `dictionaries` folder beside the VST3 and restart the DAW. Missing files fall back to the remaining dictionaries and language rules. |
| The next preset keeps the previous words | Switch **LOCK** off and load the preset again. |
