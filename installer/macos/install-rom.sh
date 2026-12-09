#!/bin/sh
# Installer invokes this script only for the selected ROM component.
set -u
model="${1:-}"
case "$model" in
  sc01) file=sc01.bin; url=https://raw.githubusercontent.com/astrocadester/Gorf/0e9830c101240217daede9fb7b0d1746b8e9e964/roms/sc01.bin; sourcehash=5daa68cc2b00ba8e86f8bb8b96e74518d6af12acb71c4c46b304e28f2479607d; hash="$sourcehash" ;;
  ssi263a) file=ssi263a.bin; url=https://raw.githubusercontent.com/hasseily/appletini-one/8473af3a763c56f16138368d41b43b78a7c3bf01/hdl/apple/ssi263_sc02_rom.mem; sourcehash=7bc71f63ec2019a9bbddd7d791b5f7dc58dff44b24e66037d045f5d60a019c11; hash=101d129a5f104e6190f2eca518bbf9ef65bf4ff92684d29eba56d9641aa02b0a ;;
  *) exit 0 ;;
esac
base="${2:-/}/Library/Application Support/STIMMVERK"
dir="$base/roms"
mkdir -p "$dir" || exit 0
sum() { /usr/bin/shasum -a 256 "$1" 2>/dev/null | /usr/bin/awk '{print $1}'; }
old=$(sum "$dir/$file")
if [ "$old" = "$hash" ] || { [ "$model" = ssi263a ] && [ "$old" = 9c3bba73319e1ed3652c85dac19874df04cbb72e62fdd63d6cbd7b34ff81f941 ]; }; then exit 0; fi
work=$(/usr/bin/mktemp -d "${TMPDIR:-/tmp}/stimmverk-rom.XXXXXXXX") || exit 0
trap 'rm -rf "$work"' EXIT HUP INT TERM
success=0
if /usr/bin/curl --fail --location --silent --show-error --max-time 60 --max-filesize 1048576 "$url" -o "$work/source" && [ "$(sum "$work/source")" = "$sourcehash" ]; then
  if [ "$model" = sc01 ]; then cp "$work/source" "$work/rom"; else "$base/tools/decode-ssi" "$work/source" "$work/rom"; fi
  if [ -f "$work/rom" ] && [ "$(/usr/bin/stat -f %z "$work/rom")" = 512 ] && [ "$(sum "$work/rom")" = "$hash" ]; then
    stage=$(/usr/bin/mktemp -d "$dir/.rom-install.XXXXXXXX")
    if [ -n "$stage" ] && /usr/bin/install -m 644 "$work/rom" "$stage/$file" && /bin/mv -f "$stage/$file" "$dir/$file"; then success=1; fi
    [ -z "$stage" ] || /bin/rmdir "$stage" 2>/dev/null || true
  fi
fi
if [ "$success" = 1 ]; then rm -f "$dir/$model-download-failed.txt"; else
  printf '%s\n' "STIMMVERK could not download or verify $file. The synthesizer was installed. Re-run the installer and select this ROM to retry." > "$dir/$model-download-failed.txt"
  /usr/bin/logger -t STIMMVERK "ROM download failed for $file; retry by selecting it in the installer."
fi
exit 0
