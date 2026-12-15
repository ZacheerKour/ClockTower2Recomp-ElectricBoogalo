#!/usr/bin/env bash
# Launch a development build for scripted testing.
#
#   tools/run_dev.sh <disc.cue> <work-dir> [extra runtime args...]
#
# The runtime is staged into <work-dir> (which receives memory cards, settings,
# keybinds and logs). Point it at a scratch folder (or a COPY of your saves):
# never at your real save folder.
# Set HEADLESS=0 to get a window instead of --headless.
# PSX_BUILD_DIR selects another build folder; PSX_EXE overrides the executable.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
disc="$(realpath "$1")"
work="$(mkdir -p "$2" && realpath "$2")"
shift 2
build="${PSX_BUILD_DIR:-$root/build/quick}"
src_exe="${PSX_EXE:-$build/ClockTower2_Recompiled}"
[ -x "$src_exe" ] || src_exe="$build/Clock_Tower_II_-_The_Struggle_Within"
if [ ! -x "$src_exe" ]; then
    echo "run_dev.sh: no executable found in $build" >&2
    exit 1
fi
src_dir="$(dirname "$src_exe")"
exe="$work/$(basename "$src_exe")"
cp -f "$src_exe" "$exe"
chmod u+x "$exe"
[ ! -f "$src_exe.execution.json" ] || cp -f "$src_exe.execution.json" "$work/"
for d in assets bios mods; do
    [ -d "$src_dir/$d" ] || continue
    mkdir -p "$work/$d"
    for item in "$src_dir/$d"/*; do
        [ -e "$item" ] || continue
        [ "$(basename "$item")" = "state.toml" ] && continue
        cp -rf "$item" "$work/$d/"
    done
done
for f in game.toml psx_game_version.txt; do
    [ ! -f "$src_dir/$f" ] || cp -f "$src_dir/$f" "$work/$f"
done
mode=(--headless)
[ "${HEADLESS:-1}" = 0 ] && mode=()
cd "$work"
export PSX_DEBUG_SERVER=1
export PSX_NO_LAUNCHER="${PSX_NO_LAUNCHER:-1}"
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-$work}"
export SDL_AUDIODRIVER="${SDL_AUDIODRIVER:-dummy}"
game_cfg="$work/game.toml"
[ -f "$game_cfg" ] || game_cfg="$root/game.toml"
exec "$exe" "${mode[@]}" --game "$game_cfg" --disc "$disc" \
    --memcard-dir "$work/saves" "$@"
