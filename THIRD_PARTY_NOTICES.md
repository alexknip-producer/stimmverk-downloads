# STIMMVERK licenses and credits

STIMMVERK and STIMMOTOR desktop code © 2026 Volgastimme / Alex Knip and
contributors. The program is licensed under GNU GPL version 3 only. You may
use, modify and redistribute it under those terms, including commercially.
All features are free and financial support is voluntary. The complete GPL
is in LICENSE. Each public version must accompany the Windows download with
its corresponding source, including dependency sources and build instructions.

| Contribution | Origin and terms |
| --- | --- |
| VOICE formant tuning, phoneme inventory, articulation, pronunciation and word banks | JIANT V10.7.16, with roots in Felucca. © 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments. GPL-3.0-only. Original credits remain in the source. See LICENSES/JIANT-NOTICE.txt and vst3/UPSTREAM.md for the revision and desktop adaptations. |
| Squash multiband DSP | Rui-727, MIT. Adapted attack and RMS timing. The complete notice accompanies the source in vst3/third_party/ott/LICENSE and the binary in licenses/OTT-LICENSE.txt. |
| CMU pronunciations | Carnegie Mellon University, 1993–2015. BSD-2-Clause. Includes the CMUdict subset inherited through JIANT. |
| Russian base vocabulary | Aleksei Viunik, 2024, MIT. Stimmverk adapts spellings, readings and stress. |
| French and German base word selections | Hermit Dave / FrequencyWords, OpenSubtitles data and supplied supplementary vocabulary. Adapted selections are distributed under CC BY-SA 4.0. Separate TSVs preserve the terms and attribution. The supplied packs incorporate classic eSpeak 1.48.15 readings. See the French and German 2000 notices for the changes and sources. |
| SV01 control model | Digital control behaviour follows Olivier Galibert’s MAME work (BSD-3-Clause). Frequency estimates come from Robert Elmer’s Casso (MIT). |
| SV02 acoustic research | Kevin Horton’s prototype drawings, Casso optical extraction, Appletini’s Phasor measurements and SSI263 Speech fits by Tamas Geczy (MIT for the latter software). See vst3/UPSTREAM.md for specific revisions and distinctions between code, captures, measurements and ROM. |
| SC-01 and SSI-263A table data | Optional downloads for SV01 and SV02 are installed in roms/. |
| VST 3 SDK and VSTGUI | Steinberg Media Technologies GmbH, SDK 3.8.1 (MIT) and VSTGUI (BSD-3-Clause). Retain the SDK and VSTGUI notices. VST is a trademark of Steinberg Media Technologies GmbH. |
| SDK support code | The SDK validator uses sheredom/json.h (Unlicense). VSTGUI includes Sean Barrett’s stb_textedit (MIT option). Its UIDescription support sources include Expat, miniz and RapidJSON with their own notices, including the msinttypes BSD notice. The RapidJSON JSON_checker example is outside the archived headers. See the dependency sources and the license files. |

For a source package see LICENSES/ and the original file headers. In the Windows
package the accompanying notices and license texts are under licenses/.
