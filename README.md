# STIMMVERK

**Virtual analog vocal synthesizer**

*Speech synthesis reimagined for music.*

[![Donate — Support Volgastimme](https://img.shields.io/badge/DONATE-SUPPORT%20VOLGASTIMME-E87524?style=for-the-badge)](https://web.tribute.tg/e/20G)

Free to use. Independent development. [Support with a donation](https://web.tribute.tg/e/20G).

STIMMVERK turns written text into something you can play. Type a line, give it a melody or a rhythm with MIDI, and shape the voice like any other synthesizer.

Inspired by 20th-century speech technology, Florian Schneider's Robovox and the instruments of Votrax, STIMMVERK explores the musical character of electronic speech. The voice can be a melodic lead, a rhythmic sequence, a synthetic choir or a sound in its own right. The machine is not trying to disappear.

[Downloads](#downloads) · [Player's manual](manual/USAGE.en.md) · [Donate](https://web.tribute.tg/e/20G)

![STIMMVERK voice panel and text editor](manual/images/voice.png)

## Words are playable

Enter your own text and decide how it moves through the music.

- **Syllable mode** — play one syllable per note and sustain its vowel.
- **NEWSPEAK** — step through the individual phonemes with MIDI notes.
- **SPEAK Human / Robot** — trigger an entire phrase with a single held key, with phrase intonation or a fixed pitch.
- **MIDI CH2** — play the words and their harmony independently. Change a chord in the middle of a vowel without restarting its consonant.

Write in English, German, Russian or French. Edit pronunciation at the phoneme level, switch voices or languages within a line, and build phrases with pauses, timing changes and loops.

## Voices and machines

Five voice models explore different approaches to electronic articulation.

| Model | Character |
| --- | --- |
| **VT06** | A reconstruction of the five-stage vocal tract of the Votrax VS-6. |
| **VT06HF** | A wideband variation of VT06. |
| **VOICE** | A singing formant synthesizer, with roots in JIANT / Felucca / FM-1. |
| **SV01** | A model of the Votrax SC-01 speech chip. |
| **SV02** | A model of the SSI-263A (SC-02 family). |

The models share a musical interface but retain their own articulation and sonic character. STIMMOTOR, the underlying synthesis engine, brings together research into speech chips, analogue vocal tracts and musical articulation. SV01 and SV02 require separate ROM data; see [ROM data](#rom-data) below.

## Shape the voice

STIMMVERK gives you control over the sound of the speech itself: formant shift, resonance, transitions, breath, consonant noise, carrier waveform and more.

**Machine Ensemble** takes a single electronic voice into polyphony and unison, with up to 64 voice layers. Detune the pitches, spread the voices across the stereo field or stagger the consonants with **Choir**. Different voices can enter separately and come together on the same vowel.

An eight-slot modulation matrix, three LFOs, two envelopes and MIDI control make the instrument playable beyond its text editor.

![STIMMVERK modulation matrix, LFOs and envelopes](manual/images/mod-matrix.png)

## EXT INPUT — a different kind of voice

Instead of the internal carrier, feed another instrument into STIMMVERK's audio sidechain. The external sound supplies the tone and harmony; STIMMVERK supplies the articulation.

Try a sustained string-machine or choir chord, a sawtooth synth, or a more abstract sound. Play the words with MIDI while the other instrument supplies the notes.

This part of STIMMVERK is a tribute to Florian Schneider's experiments with Votrax. His correspondence with engineer Richard Gagnon describes the idea of feeding a musical source through a speech synthesizer's vocal tract. [Letters and diagrams from the Gagnon archive](https://www.juliensauctions.com/en/articles/florian-schneider-new-documents-reveal-the-dna-of-robot-pop).

## Downloads

**[Download STIMMVERK 1.0 for Windows x64 (VST3)](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/downloads/1.0/Stimmverk-1.0-f2470f4-Windows-x64-Setup.exe)**

Run the installer to install the plug-in, dictionaries and ten factory presets. A Windows x64 DAW with VST3 instrument support is required.

[Portable ZIP](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/downloads/1.0/Stimmverk-1.0-f2470f4-Windows-x64.zip) · [Source code](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/downloads/1.0/Stimmverk-v1.0-Source.zip) · [Checksums](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/downloads/1.0/SHA256SUMS.txt)

### ROM data

**The original SC-01 and SSI-263A ROM data are not included in the STIMMVERK distribution.**

The Windows installer can download the corresponding ROM data from third-party sources during installation. These optional downloads enable the SV01 and SV02 voice models. Both options are selected by default and can be disabled for an offline installation. VOICE, VT06 and VT06HF work without them.

You can rerun the installer to add the ROMs later, or supply your own compatible ROM files. For manual installation and ROM file locations, see the [player's manual](manual/USAGE.en.md).

### Documentation

[Player's manual](manual/USAGE.en.md) · [Download PDF](manual/Stimmverk-EN.pdf)

The screenshots and manuals document development builds; some interface details may differ in version 1.0.

Enjoy the instrument? **[Support Volgastimme with a donation](https://web.tribute.tg/e/20G)**.

## Origins & credits

STIMMVERK is an independent musical instrument by Volgastimme / Alex Knip. It brings historical speech-synthesis ideas into a contemporary performance and sound-design environment rather than attempting to reproduce one particular machine in its entirety.

The VT06 vocal tract was developed from Richard Gagnon's patent and refined against recordings and listening tests. The VOICE model and parts of its articulation and language system build on [JIANT](https://github.com/juanjiant-bit/JIANT) by Leo Kuroshita / Hügelton Instruments. The chip models draw on speech-synthesis research and the work of the emulation community. Full technical credits and third-party notices accompany the source and binary packages.

STIMMVERK is an independent project, not affiliated with Kraftwerk or Votrax.

## Support

STIMMVERK is free to use, with no paid feature tiers. The program is licensed under GNU GPL v3 only (GPL-3.0-only). The corresponding source archive in the Downloads section contains editable sources, build instructions and third-party notices. GitHub's automatic source archives contain only this presentation repository, not the plug-in source code.

If you enjoy the instrument and would like to support further experiments:

**[Support Volgastimme](https://web.tribute.tg/e/20G)**

Support is entirely voluntary.

[Font notices for the PDF manuals](manual/FONT-NOTICES.txt)

---

**VOLGASTIMME** · Alex Knip · Saratov
