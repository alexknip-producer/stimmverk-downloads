# STIMMVERK

**Virtual analog vocal synthesizer**

*Speech synthesis reimagined for music.*

<details>
<summary><img alt="Donate / Support VOLGASTIMME" src="https://img.shields.io/badge/DONATE-SUPPORT%20VOLGASTIMME-506477?style=for-the-badge&amp;labelColor=293B4D"></summary>

- <a href="https://t.me/tribute/app?startapp=dVJH">Tribute <img src="https://raw.githubusercontent.com/alexknip-volgastimme/alexknip-volgastimme.github.io/main/assets/telegram.svg" width="16" height="16" alt="Telegram"></a>
- <a href="https://boosty.to/volgastimme/donate">Boosty <img src="https://raw.githubusercontent.com/alexknip-volgastimme/alexknip-volgastimme.github.io/main/assets/web.svg" width="16" height="16" alt=""></a>

</details>

STIMMVERK is an independent, free-to-use musical instrument inspired by 20th-century speech technology, Florian Schneider's Robovox and the instruments of Votrax.

Write the words. Play the melody. Shape the voice.

From rhythmic electronic speech to melodic voices and machine choirs, STIMMVERK brings speech synthesis into the world of musical performance and sound design. The machine is not trying to sound human.

[Downloads](#downloads) · [Player's manual](manual/USAGE.en.md) · [Tribute](https://t.me/tribute/app?startapp=dVJH) · [Boosty](https://boosty.to/volgastimme/donate)

![STIMMVERK voice panel and text editor](manual/images/voice.png)

## Words are playable

Text becomes musical material. Play it syllable by syllable, articulate individual phonemes or let the synthesizer speak an entire phrase.

- **Syllable mode** — play one syllable per note and sustain its vowel.
- **NEWSPEAK** — advance through individual phonemes with MIDI notes.
- **SPEAK Human / Robot** — trigger an entire phrase with speech intonation or at a fixed pitch.
- **MIDI CH2** — control articulation and harmony independently, even changing chords in the middle of a vowel.

Write in English, German, Russian or French. Edit pronunciation at the phoneme level, switch languages and voice models within a line, and construct phrases with pauses, timing changes and loops.

## Voices and machines

Five voice models explore different approaches to electronic speech.

| Model | Character |
| --- | --- |
| **VT06** | A reconstruction of the five-stage vocal tract of the Votrax VS-6. |
| **VT06HF** | A wideband variation of VT06. |
| **VOICE** | A singing formant synthesizer, with roots in JIANT / Felucca / FM-1. |
| **SV01** | A model of the Votrax SC-01 speech chip. |
| **SV02** | A model of the SSI-263A (SC-02 family). |

The models share a common musical interface while retaining their individual articulation and sonic character. Their underlying engine, **STIMMOTOR**, brings together research into speech chips, analog vocal tracts and musical articulation.

SV01 and SV02 require separate ROM data. See [ROM data](#rom-data).

## Shape the voice

Formants, resonance, articulation, breath, consonant noise and carrier waveform are all part of the sound design. Change the character of a voice without changing the words it speaks.

**Machine Ensemble** extends a single electronic voice into polyphony and unison, with up to 64 voice layers. Detune the pitches, distribute voices across the stereo field and stagger their articulation with **Choir**.

An eight-slot modulation matrix, three LFOs, two envelopes and MIDI control bring movement to the voice.

![STIMMVERK modulation matrix, LFOs and envelopes](manual/images/mod-matrix.png)

## EXT INPUT

Give another instrument a voice.

Route an external audio signal into STIMMVERK's sidechain instead of using its internal carrier. The incoming signal provides the tone and harmony; STIMMVERK provides the articulation.

A sustained synthesizer chord, an electronic choir, a string machine or an abstract texture can take on the articulation of speech.

EXT INPUT pays tribute to Florian Schneider's experiments with Votrax. His correspondence with engineer Richard Gagnon describes the idea of feeding a musical source through a speech synthesizer's vocal tract.

[Letters and diagrams from the Gagnon archive](https://www.juliensauctions.com/en/articles/florian-schneider-new-documents-reveal-the-dna-of-robot-pop)

## Downloads

**STIMMVERK 1.0 — Windows x64 / VST3**

**[Download STIMMVERK 1.0 installer for Windows x64 (VST3)](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/downloads/1.0/Stimmverk-1.0-f2470f4-Windows-x64-Setup.exe)**

The installer includes the plug-in, dictionaries and ten factory presets.

- [Source code — STIMMVERK 1.0](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/downloads/1.0/Stimmverk-v1.0-Source.zip)
- [SHA-256 checksums](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/downloads/1.0/SHA256SUMS.txt)

### ROM data

**The original SC-01 and SSI-263A ROM data are not included in the STIMMVERK distribution.**

The Windows installer can download the corresponding ROM data from third-party sources during installation. These optional downloads enable the SV01 and SV02 voice models. Both options are selected by default and can be disabled for an offline installation.

VOICE, VT06 and VT06HF do not require these ROMs.

You can also supply your own compatible ROM files or rerun the installer to add them later.

### Documentation

[Player's manual](manual/USAGE.en.md) · [PDF manual](manual/Stimmverk-EN.pdf)

## Origins & credits

STIMMVERK is a tribute to the pioneers of electronic speech and its musical applications — not a reproduction of one particular historical instrument.

The VT06 vocal tract was developed from Richard Gagnon's patent and refined through measurements and listening tests. The VOICE model and parts of its articulation and language system build on [JIANT](https://github.com/juanjiant-bit/JIANT) by Leo Kuroshita / Hügelton Instruments, with roots in Felucca. The chip models draw on speech-synthesis research and the work of the emulation community.

Full technical credits and third-party notices are included in the corresponding source archive.

STIMMVERK is an independent project and is not affiliated with Kraftwerk or Votrax.

## License & support

STIMMVERK is licensed under GNU GPL v3 only (GPL-3.0-only). All features are free. The source archive linked above contains the editable sources, build instructions and third-party notices. GitHub's automatic source archives contain the presentation repository, not the plug-in source code.

STIMMVERK is developed independently under Volgastimme. If you enjoy the instrument, your support helps further development and new musical experiments.

<details>
<summary><img alt="Donate / Support VOLGASTIMME" src="https://img.shields.io/badge/DONATE-SUPPORT%20VOLGASTIMME-506477?style=for-the-badge&amp;labelColor=293B4D"></summary>

- <a href="https://t.me/tribute/app?startapp=dVJH">Tribute <img src="https://raw.githubusercontent.com/alexknip-volgastimme/alexknip-volgastimme.github.io/main/assets/telegram.svg" width="16" height="16" alt="Telegram"></a>
- <a href="https://boosty.to/volgastimme/donate">Boosty <img src="https://raw.githubusercontent.com/alexknip-volgastimme/alexknip-volgastimme.github.io/main/assets/web.svg" width="16" height="16" alt=""></a>

</details>

All donations are voluntary.

---

**VOLGASTIMME** · Alex Knip · Saratov
