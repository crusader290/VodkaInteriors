#!/usr/bin/env bash
# Run the port's tests natively. usage: tests/run.sh   (VI_RELEASED_MOD=folder also reads a release's interiors)
# Needs VISE's SDK headers (VISE_SDK, or ../../VISE beside this repository) and nlohmann/json.
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd)
sdk=${VISE_SDK:-$here/../../VISE/sdk/include}
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
flags=(-std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=all -I"$sdk")
"${HOST_CXX:-g++}" "${flags[@]}" "$here/tests/test_interior.cpp" "$here/src/interior.cpp" -o "$out/test_interior"
"${HOST_CXX:-g++}" "${flags[@]}" "$here/tests/test_doorway.cpp" "$here/src/game.cpp" -o "$out/test_doorway"
"$out/test_interior"
"$out/test_doorway"
