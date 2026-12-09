# SPDX-License-Identifier: GPL-3.0-only
# Run in a Visual Studio 2022 x64 developer shell.
param(
    [string] $Sdk = (Join-Path $PSScriptRoot '../vst3sdk'),
    [string] $Build = (Join-Path $PSScriptRoot 'build'),
    [ValidateSet('Release', 'Debug')] [string] $Configuration = 'Release'
)
$ErrorActionPreference = 'Stop'
$sdkRoot = (Resolve-Path -LiteralPath $Sdk).Path.Replace('\', '/')
cmake -S $PSScriptRoot -B $Build -A x64 "-DVST3_SDK_ROOT=$sdkRoot" -DSTIMMVERK_VSTGUI=ON "-DSTIMMVERK_EXT_INPUT_TRACE=$([int]($env:STIMMVERK_EXT_INPUT_TRACE -eq '1'))"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$targets = @(
    'Stimmverk', 'validator', 'engine_test', 'voice_data_test', 'formant_track_test', 'zerfall_test',
    'modulation_test', 'modulation_audio_test', 'modulation_features_test',
    'audio_rate_test', 'voice_level_test', 'vt06hf_eq_test', 'editor_layout_test',
    'phonetics_test', 'sc02_test', 'plugin_test', 'runtime_test',
    'ext_input_render_test', 'vstgui_editor_test'
)
cmake --build $Build --config $Configuration --parallel 2 --target @targets
exit $LASTEXITCODE
