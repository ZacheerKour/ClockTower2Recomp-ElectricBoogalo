#!/usr/bin/env bash
# Copy a built runtime into a scratch folder for testing, so settings.toml,
# keybinds.ini, input.ini and memory cards are written there and never next to
# the real build or in a player's own install.
#
#   tools/stage_test_copy.sh <build-dir> <scratch-dir> [saves-to-copy]
set -euo pipefail
build="$(realpath "$1")"
dest="$(mkdir -p "$2" && realpath "$2")"
exe="$(ls "$build"/*.execution.json | head -1)"; exe="${exe%.execution.json}"
cp "$exe" "$exe.execution.json" "$dest/"
for d in assets bios mods; do
    [ -d "$build/$d" ] && rm -rf "${dest:?}/$d" && cp -r "$build/$d" "$dest/$d"
done
rm -f "$dest/mods/state.toml"
for f in game.toml psx_game_version.txt; do
    [ -f "$build/$f" ] && cp "$build/$f" "$dest/"
done
mkdir -p "$dest/saves"
if [ "${3:-}" ]; then cp -r "$3"/. "$dest/saves/"; fi
echo "$dest/$(basename "$exe")"
