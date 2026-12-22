#!/usr/bin/env bash
# Build addon-packs.asi, the VISE plugin for VODKA. usage: build.sh [OUT_DIR]
# Needs MinGW-w64 (x86_64-w64-mingw32-g++), nlohmann/json's header, and VISE's SDK headers (VISE_SDK, or ../../VISE
# beside this repository). On Windows, MSYS2's mingw-w64-x86_64-gcc and mingw-w64-x86_64-nlohmann-json do the same.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${1:-$here/build}
sdk=${VISE_SDK:-$here/../../VISE/sdk/include}
[ -f "$sdk/vise.h" ] || { echo "no VISE SDK at $sdk: set VISE_SDK to VISE's sdk/include"; exit 1; }
json=${JSON_INCLUDE:-/usr/include}
[ -f "$json/nlohmann/json.hpp" ] || { echo "no nlohmann/json.hpp under $json: set JSON_INCLUDE"; exit 1; }
# Only nlohmann's folder is put on the include path: the host's own system headers must not reach a Windows build.
mkdir -p "$out/include"
rm -rf "$out/include/nlohmann"
cp -r "$json/nlohmann" "$out/include/"
json=$out/include
cxx=${CXX:-x86_64-w64-mingw32-g++-posix}
command -v "$cxx" > /dev/null || cxx=x86_64-w64-mingw32-g++

mkdir -p "$out"
# -ffile-prefix-map keeps the builder's folders out of the plugin, as release.sh does for loader-mod.
"$cxx" -std=c++20 -O2 -Wall -Wextra -shared \
	-ffile-prefix-map="$here"=/source -ffile-prefix-map="$sdk"=/vise \
	-I"$sdk" -isystem "$json" \
	"$here"/src/plugin.cpp "$here"/src/game.cpp "$here"/src/interior.cpp "$here"/src/doorway.cpp "$here"/src/entry_thunk.S \
	-static -static-libgcc -static-libstdc++ -s \
	-Wl,--no-insert-timestamp \
	-o "$out/addon-packs.asi"
echo "$out/addon-packs.asi"
