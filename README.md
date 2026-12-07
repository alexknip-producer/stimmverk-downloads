# Stimmverk

Stimmverk is a vocal synthesizer for Windows. The words come from a line of text, the melody and rhythm from a keyboard. Each note can carry a syllable, or a single held key can set a whole line in motion in SPEAK mode.

[Русская страница](README.ru.md) · [Player’s manual](manual/USAGE.en.md) · [Руководство музыканта](manual/USAGE.ru.md)

![Stimmverk’s voice panel, with the German opening phrase in the lyric editor](manual/images/voice.png)

## From the workbench

Florian Schneider’s studio experiments with Kraftwerk inspired me to build Stimmverk. In his letters to Votrax engineer Richard Gagnon, he described feeding another synthesizer into a speech synthesizer’s vocal tract. A keyboard chord could take on the articulation of a word. That idea found its way into Stimmverk’s external input. [Letters and diagrams from the Gagnon archive](https://www.juliensauctions.com/en/articles/florian-schneider-new-documents-reveal-the-dna-of-robot-pop)

A chord played with an Orchestron **Choir** or **Strings** sample makes a good source for **EXT INPUT**. The chord can hang in the air while Stimmverk gives it words. To my ear, that’s the sound of 1975.

SV01 is based on a dump of the Votrax SC-01 chip’s ROM. Its 512-byte phoneme table includes the timing of each sound.

VT06 grew out of a different process. The original Votrax VS-6 was a large rack-mounted speech synthesizer with an analogue vocal tract. There is no available dump for it. I used Gagnon’s patent to reconstruct the signal path and tuned the model by ear against recordings. A recording of a German count was particularly useful. A slightly longer hiss in *zwei* was enough to change where the vowel fell against the beat.

## The machine choir

Stimmverk has five voice models. VOICE is a singing formant synthesizer. VT06 and VT06HF are based on the VS-6 vocal tract, while SV01 and SV02 model the SC-01 and SSI-263A speech chips. Some of their differences are easiest to hear in the first instant of a word, as a consonant gives way to a vowel.

STIMMOTOR gives these voices their articulation. Its design grew out of work on speech chips, analogue vocal tracts and the way a singer moves between notes. The VOICE model carries forward formant tuning, articulation rules and word banks from JIANT, with roots in Felucca by Leo Kuroshita and Hügelton Instruments.

Several singers can hold the same pitch and still come in a little apart. The **Choir** control sets how far their entrances can spread in time. On a word like *sea*, the individual *s* sounds can be heard across the stereo field when **Image** spreads the voices. They settle into one long vowel.

## Download

**[Download STIMMVERK 1.0 for Windows x64 (VST3)](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/downloads/1.0/Stimmverk-1.0-f2470f4-Windows-x64-Setup.exe)**

Run the installer to install the plug-in, dictionaries and ten factory presets. SC-01 and SSI-263A voice data are downloaded separately during installation. Both options are selected by default.

[Portable ZIP](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/downloads/1.0/Stimmverk-1.0-f2470f4-Windows-x64.zip) · [Source code](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/downloads/1.0/Stimmverk-v1.0-Source.zip) · [Checksums](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/downloads/1.0/SHA256SUMS.txt)

| Read on GitHub | Download the manual |
| --- | --- |
| [English manual](manual/USAGE.en.md) | [English PDF](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/manual/Stimmverk-EN.pdf) |
| [Руководство на русском](manual/USAGE.ru.md) | [PDF на русском](https://github.com/alexknip-volgastimme/stimmverk-downloads/raw/refs/heads/main/manual/Stimmverk-RU.pdf) |

## License and support

All voices and controls are free. If you would like to support development, donations are welcome and entirely voluntary. Stimmverk is licensed under **GPL-3.0-only**. Each public release will include a **Stimmverk-v…-Source.zip** beside the Windows download, with the editable sources for that version, build instructions and third-party notices. Choose that attachment when downloading the source. GitHub’s automatic source links contain this presentation page and its manuals.

[Font notices for the PDF manuals](manual/FONT-NOTICES.txt)

Volgastimme / Alex Knip · Saratov
