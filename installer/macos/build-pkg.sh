#!/bin/bash
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd)
build=${1:?build directory required}
out=${2:?output directory required}
work=$(mktemp -d "${TMPDIR:-/tmp}/stimmverk-pkg.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
mkdir -p "$out" "$work/vst/Library/Audio/Plug-Ins/VST3" "$work/au/Library/Audio/Plug-Ins/Components" "$work/shared/Library/Application Support/STIMMVERK/tools" "$work/scripts/sc01" "$work/scripts/ssi263a"
base="$work/shared/Library/Application Support/STIMMVERK"
ditto "$build/VST3/Release/Stimmverk.vst3" "$work/vst/Library/Audio/Plug-Ins/VST3/Stimmverk.vst3"
ditto "$build/VST3/Release/Stimmverk.component" "$work/au/Library/Audio/Plug-Ins/Components/Stimmverk.component"
cp -R "$repo/dictionaries" "$base/"
mkdir -p "$work/shared/Library/Audio/Presets/Volgastimme/Stimmverk" "$work/shared/Library/Audio/Presets/VST3/Volgastimme/Stimmverk"
cp "$repo"/presets/*.vstpreset "$work/shared/Library/Audio/Presets/VST3/Volgastimme/Stimmverk/"
python3 "$repo/tools/macos_presets.py" "$repo/presets" "$work/shared/Library/Audio/Presets/Volgastimme/Stimmverk"
cp "$repo/installer/macos/install-rom.sh" "$base/tools/"
xcrun clang -Os -arch arm64 -arch x86_64 -mmacosx-version-min=11.0 "$repo/installer/macos/decode-ssi.c" -o "$base/tools/decode-ssi"
lipo "$base/tools/decode-ssi" -verify_arch arm64 x86_64
sign_flags=()
if [[ -n ${MACOS_APP_IDENTITY:-} ]]; then sign_flags=(--options runtime --timestamp); fi
codesign --force --sign "${MACOS_APP_IDENTITY:--}" ${sign_flags[@]+"${sign_flags[@]}"} "$base/tools/decode-ssi"
for format in vst au shared; do pkgbuild --root "$work/$format" --identifier "org.volgastimme.stimmverk.$format" --version 1.0 --install-location / "$work/$format.pkg"; done
for rom in sc01 ssi263a; do
  cat > "$work/scripts/$rom/postinstall" <<SCRIPT
#!/bin/sh
"\${3:-/}/Library/Application Support/STIMMVERK/tools/install-rom.sh" $rom "\${3:-/}"
SCRIPT
  chmod +x "$work/scripts/$rom/postinstall"
  pkgbuild --nopayload --scripts "$work/scripts/$rom" --identifier "org.volgastimme.stimmverk.$rom" --version 1.0 "$work/$rom.pkg"
done
sign_args=()
if [[ -n ${MACOS_INSTALLER_IDENTITY:-} ]]; then sign_args=(--sign "$MACOS_INSTALLER_IDENTITY"); fi
productbuild ${sign_args[@]+"${sign_args[@]}"} --distribution "$repo/installer/macos/distribution.xml" --resources "$repo/installer/macos" --package-path "$work" "$out/Stimmverk-macOS-Universal-UNNOTARIZED.pkg"
