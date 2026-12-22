#!/usr/bin/env bash
# Load the built plugin in tests/harness.cpp under Wine. usage: tests/run_harness.sh [PLUGIN.asi]
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
sdk=${VISE_SDK:-$here/../../VISE/sdk/include}
plugin=${1:-$here/build/addon-packs.asi}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cxx=${CXX:-x86_64-w64-mingw32-g++-posix}
"$cxx" -std=c++20 -O1 -I"$sdk" "$here/tests/harness.cpp" -static -o "$work/harness.exe"

# A plugins folder as a player would have it, with two interiors and a broken file.
mkdir -p "$work/plugins/addon-packs/interiors"
cp "$plugin" "$work/plugins/addon-packs.asi"
echo '{"pack":"int_alpha","map_file":"0011223344556677","inside":[1,2,3],"building":null}' > "$work/plugins/addon-packs/interiors/int_alpha.json"
echo '{"pack":"int_beta","map_file":"8899aabbccddeeff","inside":[4,5,6]}' > "$work/plugins/addon-packs/interiors/int_beta.json"
echo '{"pack":' > "$work/plugins/addon-packs/interiors/broken.json"

# A clean environment: Wine 9 crashes on some inherited variables.
wine_env=(env -i PATH=/usr/bin:/bin HOME="$work" WINEPREFIX="$work/prefix" WINEDEBUG=-all)
status=0
for mode in "" late patched; do
	(cd "$work" && "${wine_env[@]}" "${WINE:-wine}" harness.exe 'plugins\addon-packs.asi' $mode 2>&1 | grep -v '^wine\(server\)\?:') || status=$?
	[ -n "$mode" ] || cp "$work/plugins/addon-packs/addon-packs.log" "$work/first.log"
done
echo "--- plugins/addon-packs/addon-packs.log, first run"
cat "$work/first.log"
exit $status
