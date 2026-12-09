# Build Stimmverk

Requirements: CMake >= 3.25, C11/C++17 compiler, VST3 SDK.
No JieLi firmware toolchain or hardware SDK is needed.

SDK version tested: Steinberg VST3 SDK 3.8.1,
commit `3cdf9ca5d1f5b1b21e0a86832aa4abe55607bd96` (MIT).

```sh
git clone --recurse-submodules https://github.com/steinbergmedia/vst3sdk.git
git -C vst3sdk checkout 3cdf9ca5d1f5b1b21e0a86832aa4abe55607bd96
git -C vst3sdk submodule update --init --recursive
cmake -S vst3 -B vst3/build -DVST3_SDK_ROOT=/absolute/path/to/vst3sdk
cmake --build vst3/build --config Release
ctest --test-dir vst3/build -C Release --output-on-failure
```

The editor uses VSTGUI from the same recursive SDK checkout. Its licence is
`vstgui4/LICENSE`. The Windows VST3 build enables the new editor by default.
The macOS text adapter exists but has not yet been validated in a Mac host;
the Linux text editor still needs a platform implementation.

On Windows use a Visual Studio 2022 x64 developer shell; add `-A x64` when
configuring. The bundle is `vst3/build/Stimmverk.vst3`. Run the SDK validator
on that directory (its executable is under `vst3/build/bin`).

For a Linux engine-only build, add `-DVOICE_BUILD_PLUGIN=OFF` and specify
`-DCMAKE_BUILD_TYPE=Release`. Cross compilation with MinGW-w64 GCC 14 POSIX
is also supported using a conventional CMake Windows toolchain file.

The desktop engine builds from `src/VoiceEngine.c` and `src/engine/`.
`VoiceSlot.h` defines the private voice state. To regenerate the integer DSP
curves, run `python3 vst3/tools/gen_voice_curves.py` from the repository root.
Normal builds use the checked-in curves. Edit pronunciation dictionaries in the
top-level `dictionaries/` folder. CMake copies it beside the bundle. Install both
folders together.

Tests cover the text limit including 512-byte transliteration, UTF-8 validation,
extended languages, polyphony, independent plugin instances, old notes surviving
text edits, note ID pairing, state serialization, keyswitches, sound and release.
On Windows vstgui_editor_test attaches the VSTGUI editor, enters Cyrillic and
checks independent instances and host automation gestures.
The SDK validator checks the VST3 ABI and lifecycle. Stimmverk has its own
plugin identity and state format; it does not migrate JVoice projects.

## Building from a public source ZIP

Extract the attached Stimmverk-v…-Source.zip into a short path. Work in the
directory containing SOURCE-INFO.json. It records the original product commit,
the SDK commit and the exact gitlinks of the modules included in vst3sdk/.
All project, SDK and editor input files for the Windows build are in the ZIP.
No Git checkout or access to the development repository is needed.

In a Visual Studio 2022 x64 developer PowerShell with CMake 3.25 or newer:

```powershell
& ./vst3/build-windows.ps1 -Build "$PWD/build"
ctest --test-dir build -C Release --output-on-failure
& ./build/bin/Release/validator.exe ./build/Stimmverk.vst3
```

Install the Stimmverk.vst3 bundle together with its sibling dictionaries/
directory. Preserve LICENSE and the component notices when redistributing.
The editable language banks are in tools/lyrics/, Russian profiles in
vst3/reference/0.9.25/, and active SPEAK weights in docs/speak-mode/timings/.
Regenerate the timing header with `python vst3/tools/gen_speak_timings.py`.
The checked-in desktop phrase and phoneme tables can be edited directly.

## Optional Voice Data

The Linux build requires the OpenSSL Crypto development package. Windows uses
BCrypt and macOS uses CommonCrypto. Building the VST3 and running the public
test suite work without either chip image. The calibrated SSI-263A test reports
a skip when its optional reference is absent.

SV01 accepts a 512-byte `sc01.bin` with SHA-1
`268b5884dce04e49e2376df3e2dc82e852b708c1`. SV02 accepts `ssi263a.bin`
with SHA-256 `101d129a5f104e6190f2eca518bbf9ef65bf4ff92684d29eba56d9641aa02b0a`
for 512 active bytes or `9c3bba73319e1ed3652c85dac19874df04cbb72e62fdd63d6cbd7b34ff81f941`
for the 2048-byte image. Select the model and use **Load ROM** for a local file
or **Locate ROM folder** for a directory containing its canonical filename.
The validated copy is shared by instances of the same module. New notes use it
immediately. Other DAW processes discover it when opening another instance.

| Platform | User directory |
|---|---|
| Windows | `%LOCALAPPDATA%/STIMMVERK/roms/` |
| macOS | `~/Library/Application Support/STIMMVERK/roms/` |
| Linux | `$XDG_DATA_HOME/STIMMVERK/roms/`, default `~/.local/share/STIMMVERK/roms/` |

Portable installations can use a sibling `roms/` directory alongside the
VST3 bundle and its `dictionaries/` directory. Missing models retain their
saved settings and produce silent layers. VOICE, VT06 and VT06HF work directly.
