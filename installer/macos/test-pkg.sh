#!/bin/bash
set -euxo pipefail
if [[ ${CI:-} != true || ${RUNNER_OS:-} != macOS ]]; then
  echo 'Run this destructive installation test only on a disposable GitHub macOS runner.' >&2
  exit 1
fi
pkg=${1:?package required}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/stimmverk-pkg-test.XXXXXXXX")
trap 'rm -rf "$tmp"' EXIT
vst='/Library/Audio/Plug-Ins/VST3/Stimmverk.vst3'
au='/Library/Audio/Plug-Ins/Components/Stimmverk.component'
shared='/Library/Application Support/STIMMVERK'
for scenario in vst au both rom; do
  sudo rm -rf "$vst" "$au" "$shared"
  python3 - "$scenario" "$tmp/choices.plist" <<'PY'
import plistlib, sys
case, path = sys.argv[1:]
values = {'vst': case in ('vst', 'both', 'rom'),
          'au': case in ('au', 'both', 'rom'),
          'sc01': case == 'rom', 'ssi263a': case == 'rom'}
with open(path, 'wb') as f:
    plistlib.dump([{'choiceIdentifier': name, 'choiceAttribute': 'selected',
                    'attributeSetting': int(value)} for name, value in values.items()], f)
PY
  sudo installer -pkg "$pkg" -target / -applyChoiceChangesXML "$tmp/choices.plist"
  test -d "$shared/dictionaries"
  test "$(find /Library/Audio/Presets/VST3/Volgastimme/Stimmverk -name '*.vstpreset' | wc -l | tr -d ' ')" = 10
  test "$(find /Library/Audio/Presets/Volgastimme/Stimmverk -name '*.aupreset' | wc -l | tr -d ' ')" = 10
  if [[ "$scenario" == au ]]; then test ! -e "$vst"; else test -d "$vst"; fi
  if [[ "$scenario" == vst ]]; then test ! -e "$au"; else test -d "$au"; fi
  if [[ "$scenario" == rom ]]; then
    test "$(shasum -a 256 "$shared/roms/sc01.bin" | cut -d' ' -f1)" = 5daa68cc2b00ba8e86f8bb8b96e74518d6af12acb71c4c46b304e28f2479607d
    test "$(shasum -a 256 "$shared/roms/ssi263a.bin" | cut -d' ' -f1)" = 101d129a5f104e6190f2eca518bbf9ef65bf4ff92684d29eba56d9641aa02b0a
  else
    test ! -e "$shared/roms/sc01.bin" && test ! -e "$shared/roms/ssi263a.bin"
  fi
done
